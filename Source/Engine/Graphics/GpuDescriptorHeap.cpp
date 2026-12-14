#include "Engine/Graphics/GpuDescriptorHeap.h"

#include <format>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        constexpr std::uint32_t kLowFreeRatioPercent = 20; ///< 空きがこの割合（%）を切ったら Warn を出す
    } // namespace

    GpuDescriptorHeap::~GpuDescriptorHeap() { Finalize(); }

    void WriteByteAddressBufferSrv(ID3D12Device* device, ID3D12Resource* buffer, std::uint64_t byteSize, const GpuDescriptor& descriptor) {
        ENGINE_ASSERT(device != nullptr && buffer != nullptr && descriptor.IsValid() && byteSize % 4 == 0, "WriteByteAddressBufferSrv needs a device, a buffer, a borrowed descriptor, and a byte size that is a multiple of 4.");
        D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format = DXGI_FORMAT_R32_TYPELESS;
        desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        desc.Buffer.FirstElement = 0;
        desc.Buffer.NumElements = static_cast<UINT>(byteSize / 4);
        desc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
        device->CreateShaderResourceView(buffer, &desc, descriptor.m_cpu);
    }

    bool GpuDescriptorHeap::Initialize(ID3D12Device* device, std::uint32_t capacity, const wchar_t* name) {
        if (m_heap) {
            return true;
        }
        ENGINE_ASSERT(device != nullptr, "device is null.");
        if (capacity == 0) {
            ENGINE_LOG_ERROR("failed: the capacity of the shader-visible descriptor heap must be positive.");
            return false;
        }
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors = capacity;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; // シェーダーから見える（GPU のハンドルを持つ。同じ種類は、コマンドリストに 1 本しか置けない）
        desc.NodeMask = 0;
        const HRESULT result = device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(m_heap.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateDescriptorHeap for the shader-visible heap (capacity={}, hr=0x{:08X}).", capacity, static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_heap->SetName(name);
        Clear();
        m_ownerThread = std::this_thread::get_id();
        m_cpuStart = m_heap->GetCPUDescriptorHandleForHeapStart();
        m_gpuStart = m_heap->GetGPUDescriptorHandleForHeapStart();
        m_incrementSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        m_capacity = capacity;
        return true;
    }

    void GpuDescriptorHeap::Finalize() {
        m_heap.Reset();
        Clear();
    }

    void GpuDescriptorHeap::Abandon() {
        (void)m_heap.Detach(); // Release しない
        Clear();
    }

    void GpuDescriptorHeap::Clear() {
        m_cpuStart = {};
        m_gpuStart = {};
        m_incrementSize = 0;
        m_capacity = 0;
        m_nextFreshIndex = 0;
        m_freeIndices.clear();
        m_pendingFrees.clear();
        m_hasWarnedLow = false;
    }

    std::optional<GpuDescriptor> GpuDescriptorHeap::TryAllocate() {
        ENGINE_ASSERT(m_heap != nullptr, "GpuDescriptorHeap is not initialized.");
        ENGINE_ASSERT(std::this_thread::get_id() == m_ownerThread, "GpuDescriptorHeap::TryAllocate is called from a thread other than the one that initialized it (main thread only).");
        std::uint32_t index = 0;
        if (!m_freeIndices.empty()) {
            index = m_freeIndices.back();
            m_freeIndices.pop_back();
        }
        else if (m_nextFreshIndex < m_capacity) {
            index = m_nextFreshIndex;
            ++m_nextFreshIndex;
        }
        else {
            // 返す予約の枡は、GPU が使い終わるまで貸せない（次のフレームの BeginFrame で戻る）
            ENGINE_LOG_ERROR(std::format("The shader-visible descriptor heap is full ({} descriptors, {} pending to be freed).", m_capacity, m_pendingFrees.size()));
            return std::nullopt;
        }
        const std::uint32_t freeCount = m_capacity - GetAllocatedCount();
        if (!m_hasWarnedLow && freeCount * 100 < m_capacity * kLowFreeRatioPercent) {
            m_hasWarnedLow = true;
            ENGINE_LOG_WARN(std::format("The shader-visible descriptor heap is running low ({} of {} descriptors are free).", freeCount, m_capacity));
        }
        GpuDescriptor descriptor;
        descriptor.m_index = index;
        descriptor.m_cpu.ptr = m_cpuStart.ptr + static_cast<SIZE_T>(index) * m_incrementSize;
        descriptor.m_gpu.ptr = m_gpuStart.ptr + static_cast<UINT64>(index) * m_incrementSize;
        return descriptor;
    }

    void GpuDescriptorHeap::FreeLater(const GpuDescriptor& descriptor, std::uint64_t fenceValue) {
        if (!descriptor.IsValid() || !m_heap) {
            return;
        }
        ENGINE_ASSERT(descriptor.m_index < m_nextFreshIndex, "The descriptor was not allocated from this heap.");
        ENGINE_ASSERT(std::this_thread::get_id() == m_ownerThread, "GpuDescriptorHeap::FreeLater is called from a thread other than the one that initialized it (main thread only).");
        m_pendingFrees.push_back(PendingFree{ descriptor.m_index, fenceValue });
    }

    std::size_t GpuDescriptorHeap::CollectFreed(std::uint64_t completedValue) {
        ENGINE_ASSERT(std::this_thread::get_id() == m_ownerThread, "GpuDescriptorHeap::CollectFreed is called from a thread other than the one that initialized it (main thread only).");
        std::size_t collected = 0;
        while (!m_pendingFrees.empty() && m_pendingFrees.front().m_fenceValue <= completedValue) {
            m_freeIndices.push_back(m_pendingFrees.front().m_index);
            m_pendingFrees.pop_front();
            ++collected;
        }
        return collected;
    }

    void GpuDescriptorHeap::CollectAllFreed() {
        for (const PendingFree& pending : m_pendingFrees) {
            m_freeIndices.push_back(pending.m_index);
        }
        m_pendingFrees.clear();
    }
} // namespace Engine
