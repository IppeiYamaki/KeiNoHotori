#include "Engine/Graphics/UploadRing.h"

#include <format>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief value を alignment（2 のべき乗）の倍数に切り上げる。
        [[nodiscard]] constexpr std::uint64_t AlignUp(std::uint64_t value, std::uint64_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }

        /// @brief Map に渡す、CPU が読み返す範囲。このリングは読み返さないので、始まりと終わりが同じ空の範囲にする（nullptr を渡すと、全体を
        ///        読むかもしれない意味になる）。
        constexpr D3D12_RANGE kNoReadBack{ 0, 0 };
    } // namespace

    UploadRing::~UploadRing() { Finalize(); }

    bool UploadRing::Initialize(ID3D12Device* device, std::uint64_t bytesPerFrame, std::uint32_t frameCount, const wchar_t* name, D3D12_HEAP_TYPE heapType) {
        if (m_buffer) {
            return true;
        }
        ENGINE_ASSERT(device != nullptr, "device is null.");
        if (bytesPerFrame == 0 || frameCount == 0) {
            ENGINE_LOG_ERROR(std::format("failed: the upload ring needs a positive size (bytesPerFrame={}, frameCount={}).", bytesPerFrame, frameCount));
            return false;
        }
        // 区画の頭がいつも境界の上限の倍数になるように（切り出した位置を、バッファの頭から見ても境界の倍数にする。m_offset を footprint の Offset に渡すため）
        if (bytesPerFrame % kMaxAlignment != 0) {
            ENGINE_LOG_ERROR(std::format("failed: the upload ring's bytes per frame must be a multiple of {} (bytesPerFrame={}).", kMaxAlignment, bytesPerFrame));
            return false;
        }
        // 1 本のバッファ。区画 i は [i × bytesPerFrame, (i + 1) × bytesPerFrame)
        const CD3DX12_HEAP_PROPERTIES heapProperties(heapType);
        const CD3DX12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(bytesPerFrame * frameCount);
        // UPLOAD のヒープは GENERIC_READ で作る決まり。GPU_UPLOAD のヒープ（Backlog 15）は COMMON で作る（バッファは読む状態へ暗黙に上がる）
        const D3D12_RESOURCE_STATES initialState = heapType == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COMMON;
        HRESULT result = device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &bufferDesc, initialState, nullptr, IID_PPV_ARGS(m_buffer.GetAddressOf()));
        TrackGpuMemory(m_buffer.Get(), GpuMemoryCategory::Upload); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the upload ring ({} bytes, hr=0x{:08X}).", bytesPerFrame * frameCount, static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_buffer->SetName(name);
        void* mapped = nullptr;
        result = m_buffer->Map(0, &kNoReadBack, &mapped);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Resource::Map for the upload ring (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            m_buffer.Reset();
            return false;
        }
        m_cpuBase = static_cast<std::byte*>(mapped);
        m_gpuBase = m_buffer->GetGPUVirtualAddress();
        m_bytesPerFrame = bytesPerFrame;
        m_frameCount = frameCount;
        m_frameIndex = 0;
        m_frameNumber = 0;
        m_used = 0;
        m_hasWarnedOverflow = false;
        return true;
    }

    void UploadRing::Finalize() {
        if (m_buffer) {
            m_buffer->Unmap(0, nullptr);
            m_buffer.Reset();
        }
        m_cpuBase = nullptr;
        m_gpuBase = 0;
        m_bytesPerFrame = 0;
        m_frameCount = 0;
        m_frameIndex = 0;
        m_frameNumber = 0;
        m_used.store(0, std::memory_order_relaxed);
        m_hasWarnedOverflow.store(false, std::memory_order_relaxed);
    }

    void UploadRing::Abandon() {
        (void)m_buffer.Detach(); // Unmap も Release もしない
        m_cpuBase = nullptr;
        m_gpuBase = 0;
        m_bytesPerFrame = 0;
        m_frameCount = 0;
        m_used.store(0, std::memory_order_relaxed);
    }

    void UploadRing::NewFrame(std::uint32_t frameIndex) {
        ENGINE_ASSERT(m_buffer != nullptr, "UploadRing is not initialized.");
        ENGINE_ASSERT(frameIndex < m_frameCount, "frameIndex is out of range.");
        m_frameIndex = frameIndex;
        ++m_frameNumber;
        m_used.store(0, std::memory_order_relaxed);
        m_hasWarnedOverflow.store(false, std::memory_order_relaxed);
    }

    std::optional<UploadAllocation> UploadRing::TryAllocate(std::uint64_t size, std::uint32_t alignment) {
        ENGINE_ASSERT(m_buffer != nullptr, "UploadRing is not initialized.");
        ENGINE_ASSERT(alignment != 0 && (alignment & (alignment - 1)) == 0, "alignment must be a power of two.");
        ENGINE_ASSERT(alignment <= kMaxAlignment, "alignment must not exceed UploadRing::kMaxAlignment (the region size is only a multiple of it).");
        // 使った量を、比べて入れ替えで進める（複数のスレッドが同時に切り出す。7d の ③。取り合いに負けたら、新しい値でやり直す）
        std::uint64_t used = m_used.load(std::memory_order_relaxed);
        std::uint64_t offset = 0;
        for (;;) {
            offset = AlignUp(used, alignment);
            if (size == 0 || offset + size > m_bytesPerFrame) {
                if (!m_hasWarnedOverflow.exchange(true, std::memory_order_relaxed)) {
                    ENGINE_LOG_ERROR(std::format("failed: the upload ring is full (frame {}, used {} of {} bytes, requested {} bytes).", m_frameIndex, used, m_bytesPerFrame, size));
                }
                return std::nullopt;
            }
            if (m_used.compare_exchange_weak(used, offset + size, std::memory_order_relaxed)) {
                break;
            }
        }
        const std::uint64_t base = static_cast<std::uint64_t>(m_frameIndex) * m_bytesPerFrame + offset;
        UploadAllocation allocation{};
        allocation.m_cpu = m_cpuBase + base;
        allocation.m_gpu = m_gpuBase + base;
        allocation.m_size = size;
        allocation.m_offset = base;
        return allocation;
    }

    std::uint64_t UploadRing::GetRemainingBytes(std::uint32_t alignment) const {
        ENGINE_ASSERT(alignment != 0 && (alignment & (alignment - 1)) == 0, "alignment must be a power of two.");
        ENGINE_ASSERT(alignment <= kMaxAlignment, "alignment must not exceed UploadRing::kMaxAlignment (the region size is only a multiple of it).");
        // TryAllocate と同じ切り上げ（今の区画で次に切り出す位置）から、区画の終わりまで（その時点の値。ほかのスレッドが切り出している間は、この後に減る）
        const std::uint64_t offset = AlignUp(m_used.load(std::memory_order_relaxed), alignment);
        return offset < m_bytesPerFrame ? m_bytesPerFrame - offset : 0;
    }
} // namespace Engine
