#include "Engine/Graphics/GpuReadback.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <utility>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    GpuReadback::~GpuReadback() { Finalize(); }

    void GpuReadback::Initialize(GraphicsDevice& device) {
        m_device = &device;
        m_ownerThread = std::this_thread::get_id();
    }

    void GpuReadback::Finalize() {
        while (!m_pending.empty()) {
            ReleaseAt(m_pending.size() - 1);
        }
        m_hasWarnedFull = false;
        m_device = nullptr;
        m_ownerThread = {};
    }

    bool GpuReadback::CanRecord(const char* functionName) {
        ENGINE_ASSERT(m_device != nullptr, "GpuReadback is not initialized.");
        ENGINE_ASSERT(m_device == nullptr || std::this_thread::get_id() == m_ownerThread, "GpuReadback records a copy from a thread other than the one that initialized it (main thread only).");
        if (m_device == nullptr || !m_device->IsFrameOpen()) {
            ENGINE_LOG_ERROR(std::format("failed: GpuReadback::{} is called outside a frame.", functionName));
            return false;
        }
        if (m_pending.size() >= kMaxPendingCount) {
            // 溢れている間は 1 回だけ出す（読まない札を残したまま毎フレーム頼む所が、行を増やし続けないように。札が上限より減ったら、また出す）
            if (!m_hasWarnedFull) {
                ENGINE_LOG_WARN(std::format("The GPU readback is not recorded because {} requests are not read yet (read them with Poll or discard them; "
                                            "further drops are not reported until some of them are read or discarded).",
                    m_pending.size()));
                m_hasWarnedFull = true;
            }
            return false;
        }
        return true;
    }

    Microsoft::WRL::ComPtr<ID3D12Resource> GpuReadback::CreateReadbackBuffer(std::uint64_t byteSize) {
        // READBACK のヒープのバッファ（CPU が Map して読む。COPY_DEST で作り、そのままにする（READBACK のヒープの資源は COPY_DEST から動かせない））
        const CD3DX12_HEAP_PROPERTIES readbackHeap(D3D12_HEAP_TYPE_READBACK);
        const CD3DX12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(byteSize);
        Microsoft::WRL::ComPtr<ID3D12Resource> readbackBuffer;
        const HRESULT result = m_device->GetDevice()->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
            IID_PPV_ARGS(readbackBuffer.GetAddressOf()));
        TrackGpuMemory(readbackBuffer.Get(), GpuMemoryCategory::Readback); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for a readback buffer ({} bytes, hr=0x{:08X}).", byteSize, static_cast<unsigned int>(result)));
            return {};
        }
        (void)readbackBuffer->SetName(L"GpuReadback");
        return readbackBuffer;
    }

    GpuReadbackTicket GpuReadback::AddPending(Microsoft::WRL::ComPtr<ID3D12Resource> readbackBuffer, std::uint64_t byteSize) {
        Pending pending;
        pending.m_id = m_nextId++;
        // このフレームの EndFrame が積む値（次に積む値。遅延解放と同じ数え方）。これが済めば、写す命令も済んでいる
        pending.m_fenceValue = m_device->GetFence().GetLastSignaledValue() + 1;
        pending.m_byteSize = byteSize;
        pending.m_buffer = std::move(readbackBuffer);
        m_pending.push_back(std::move(pending));
        return GpuReadbackTicket{ m_pending.back().m_id };
    }

    GpuReadbackTicket GpuReadback::RecordCopy(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, GpuBuffer& buffer) {
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        if (!CanRecord("RecordCopy")) {
            return {};
        }
        const std::uint64_t byteSize = buffer.GetByteSize();
        Microsoft::WRL::ComPtr<ID3D12Resource> readbackBuffer = CreateReadbackBuffer(byteSize);
        if (readbackBuffer == nullptr) {
            return {};
        }
        // 今の状態から COPY_SOURCE へ移して写し、元の状態へ戻す（区切りの外なら COMMON → COPY_SOURCE → COMMON）
        TrackedResource& tracked = buffer.GetTrackedResource();
        const D3D12_RESOURCE_STATES previous = tracked.m_state;
        tracker.Transition(tracked, D3D12_RESOURCE_STATE_COPY_SOURCE);
        tracker.Flush(commandList);
        commandList->CopyBufferRegion(readbackBuffer.Get(), 0, buffer.GetResource(), 0, byteSize);
        tracker.Transition(tracked, previous);
        tracker.Flush(commandList);
        return AddPending(std::move(readbackBuffer), byteSize);
    }

    GpuReadbackTicket GpuReadback::RecordCopyTexel(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, TrackedResource& texture, std::uint32_t x, std::uint32_t y) {
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        ENGINE_ASSERT(texture.m_resource != nullptr, "texture has no resource.");
        if (texture.m_resource == nullptr || !CanRecord("RecordCopyTexel")) {
            return {};
        }
        const D3D12_RESOURCE_DESC desc = texture.m_resource->GetDesc();
        if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.SampleDesc.Count != 1 || x >= desc.Width || y >= desc.Height) {
            ENGINE_LOG_ERROR(std::format("failed: GpuReadback::RecordCopyTexel reads the texel ({}, {}) of a texture that is not a single-sample 2D texture or is smaller ({}x{}).", x, y,
                desc.Width, desc.Height));
            return {};
        }
        // 1 × 1 のテクスチャの置き方を GetCopyableFootprints で取る（行のピッチの境目は D3D12 が決める。手で計算しない。FW12-GPU-005）。テクセルはバッファの頭に入る
        D3D12_RESOURCE_DESC texelDesc = desc;
        texelDesc.Width = 1;
        texelDesc.Height = 1;
        texelDesc.DepthOrArraySize = 1;
        texelDesc.MipLevels = 1;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT64 byteSize = 0;
        m_device->GetDevice()->GetCopyableFootprints(&texelDesc, 0, 1, 0, &footprint, nullptr, nullptr, &byteSize);
        Microsoft::WRL::ComPtr<ID3D12Resource> readbackBuffer = CreateReadbackBuffer(byteSize);
        if (readbackBuffer == nullptr) {
            return {};
        }
        const CD3DX12_TEXTURE_COPY_LOCATION destination(readbackBuffer.Get(), footprint);
        const CD3DX12_TEXTURE_COPY_LOCATION source(texture.m_resource.Get(), 0);
        const D3D12_BOX box{ x, y, 0, x + 1, y + 1, 1 };
        // 今の状態から COPY_SOURCE へ移して写し、元の状態へ戻す
        const D3D12_RESOURCE_STATES previous = texture.m_state;
        tracker.Transition(texture, D3D12_RESOURCE_STATE_COPY_SOURCE);
        tracker.Flush(commandList);
        commandList->CopyTextureRegion(&destination, 0, 0, 0, &source, &box);
        tracker.Transition(texture, previous);
        tracker.Flush(commandList);
        return AddPending(std::move(readbackBuffer), byteSize);
    }

    GpuReadbackStatus GpuReadback::Poll(const GpuReadbackTicket& ticket, std::span<std::byte> outBytes) {
        ENGINE_ASSERT(m_device == nullptr || std::this_thread::get_id() == m_ownerThread, "GpuReadback::Poll is called from a thread other than the one that initialized it (main thread only).");
        const auto found = std::ranges::find(m_pending, ticket.m_id, &Pending::m_id);
        if (!ticket.IsValid() || found == m_pending.end() || m_device == nullptr) {
            return GpuReadbackStatus::Lost;
        }
        const std::size_t index = static_cast<std::size_t>(found - m_pending.begin());
        // 落ちたデバイスでは、フェンスの完了した値が UINT64_MAX になり、下の比べを「済んだ」と取り違える（写していないバッファの中身を Ready で返してしまう）。
        // Present の後から次の BeginFrame までに落ちると IsDeviceLost はまだ false なので、フェンスの印で確かめる（落ちた Error は GraphicsDevice が 1 回だけ出す）。
        // 完了した値は 1 回だけ読む（確かめと比べの間に落ちても、印を「済んだ」と取り違えない）
        const std::uint64_t completedValue = m_device->GetFence().GetCompletedValue();
        if (m_device->IsDeviceLost() || (completedValue == UINT64_MAX && m_device->PollDeviceLost())) {
            ReleaseAt(index); // 落ちたデバイスの物は、ReleaseLater が Release せずに捨てる
            return GpuReadbackStatus::Lost;
        }
        if (completedValue < found->m_fenceValue) {
            return GpuReadbackStatus::Pending;
        }
        const std::size_t copySize = static_cast<std::size_t>(std::min<std::uint64_t>(found->m_byteSize, outBytes.size()));
        // 読む範囲だけを知らせて Map する（書かないので、Unmap の範囲は空）
        const D3D12_RANGE readRange{ 0, copySize };
        void* mapped = nullptr;
        const HRESULT result = found->m_buffer->Map(0, &readRange, &mapped);
        if (FAILED(result)) {
            // デバイスが落ちたための失敗なら、落ちた Error だけにする（重ねて出さない。GraphicsDevice::TryReadBackBuffer の Map の失敗と同じ）
            if (!m_device->PollDeviceLost()) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Resource::Map for a readback buffer (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            }
            ReleaseAt(index);
            return GpuReadbackStatus::Lost;
        }
        std::memcpy(outBytes.data(), mapped, copySize);
        const D3D12_RANGE writtenRange{ 0, 0 };
        found->m_buffer->Unmap(0, &writtenRange);
        ReleaseAt(index);
        return GpuReadbackStatus::Ready;
    }

    void GpuReadback::Discard(const GpuReadbackTicket& ticket) {
        ENGINE_ASSERT(m_device == nullptr || std::this_thread::get_id() == m_ownerThread, "GpuReadback::Discard is called from a thread other than the one that initialized it (main thread only).");
        const auto found = std::ranges::find(m_pending, ticket.m_id, &Pending::m_id);
        if (ticket.IsValid() && found != m_pending.end()) {
            ReleaseAt(static_cast<std::size_t>(found - m_pending.begin()));
        }
    }

    void GpuReadback::ReleaseAt(std::size_t index) {
        if (m_device != nullptr) {
            // 読んだ物は GPU が使い終わっているが、捨てる物はまだ写しているかもしれないので、どちらも遅延解放の列へ（FW12-GPU-003）
            m_device->ReleaseLater(std::move(m_pending[index].m_buffer));
        }
        m_pending.erase(m_pending.begin() + static_cast<std::ptrdiff_t>(index));
        if (m_pending.size() < kMaxPendingCount) {
            m_hasWarnedFull = false; // 枠が空いた（次に溢れたら、また Warn を出す）
        }
    }
} // namespace Engine
