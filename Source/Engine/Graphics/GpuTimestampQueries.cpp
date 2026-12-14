#include "Engine/Graphics/GpuTimestampQueries.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <format>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief タイムスタンプのクエリの結果 1 つの大きさ（ResolveQueryData が書く UINT64）。
        constexpr std::uint64_t kBytesPerQuery = sizeof(std::uint64_t);
    } // namespace

    GpuTimestampQueries::~GpuTimestampQueries() { Finalize(); }

    bool GpuTimestampQueries::Initialize(ID3D12Device* device, ID3D12CommandQueue* queue, std::uint32_t frameCount, const wchar_t* name) {
        if (m_queryHeap) {
            return true;
        }
        ENGINE_ASSERT(device != nullptr, "device is null.");
        ENGINE_ASSERT(queue != nullptr, "queue is null.");
        if (frameCount == 0) {
            ENGINE_LOG_ERROR("failed: the timestamp queries need at least one frame region (frameCount=0).");
            return false;
        }
        // 1 秒のティック数（キューの種類で違う。ティックを ms にするのに使う）
        HRESULT result = queue->GetTimestampFrequency(&m_ticksPerSecond);
        if (FAILED(result) || m_ticksPerSecond == 0) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12CommandQueue::GetTimestampFrequency (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            m_ticksPerSecond = 0;
            return false;
        }
        // クエリのヒープ: 組ごとの区画に、区切りの始まりと終わりの 2 つずつ（D3D11 のクエリのオブジェクトが、D3D12 ではヒープの中の番号になる）
        const std::uint32_t queryCount = kMaxSectionsPerFrame * 2 * frameCount;
        D3D12_QUERY_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        heapDesc.Count = queryCount;
        heapDesc.NodeMask = 0;
        result = device->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(m_queryHeap.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateQueryHeap for timestamps ({} queries, hr=0x{:08X}).", queryCount, static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_queryHeap->SetName(name);
        // 読み戻しのヒープ（CPU が読める）のバッファ。ResolveQueryData の写す先は COPY_DEST で作る（読み戻しのヒープのバッファは、この状態のまま使う）
        const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_READBACK);
        const CD3DX12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(kBytesPerQuery * queryCount);
        result = device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(m_readbackBuffer.GetAddressOf()));
        TrackGpuMemory(m_readbackBuffer.Get(), GpuMemoryCategory::Readback); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the timestamp readback buffer ({} bytes, hr=0x{:08X}).", kBytesPerQuery * queryCount,
                static_cast<unsigned int>(result)));
            m_queryHeap.Reset();
            return false;
        }
        (void)m_readbackBuffer->SetName(std::format(L"{}Readback", name).c_str());
        m_regions.clear();
        for (std::uint32_t index = 0; index < frameCount; ++index) {
            m_regions.push_back(std::make_unique<FrameRegion>());
        }
        m_frameIndex = 0;
        m_hasWarnedFull.store(false, std::memory_order_relaxed);
        return true;
    }

    void GpuTimestampQueries::Finalize() {
        m_readbackBuffer.Reset();
        m_queryHeap.Reset();
        m_regions.clear();
        m_ticksPerSecond = 0;
        m_frameIndex = 0;
        m_hasWarnedFull.store(false, std::memory_order_relaxed);
    }

    void GpuTimestampQueries::Abandon() {
        (void)m_readbackBuffer.Detach(); // Release しない
        (void)m_queryHeap.Detach();
        m_regions.clear();
        m_ticksPerSecond = 0;
        m_frameIndex = 0;
        m_hasWarnedFull.store(false, std::memory_order_relaxed);
    }

    std::uint32_t GpuTimestampQueries::GetSectionCount(const FrameRegion& region) {
        // 上限を超えた Begin は番号だけ進めて記録しないので、数は上限で切る
        return std::min(region.m_sectionCount.load(std::memory_order_relaxed), kMaxSectionsPerFrame);
    }

    void GpuTimestampQueries::NewFrame(std::uint32_t frameIndex) {
        if (!m_queryHeap) {
            return;
        }
        ENGINE_ASSERT(frameIndex < m_regions.size(), "frameIndex is out of range.");
        m_frameIndex = frameIndex;
        FrameRegion& region = *m_regions[frameIndex];
        region.m_sectionCount.store(0, std::memory_order_relaxed);
        region.m_isResolved = false;
    }

    std::optional<std::uint32_t> GpuTimestampQueries::Begin(ID3D12GraphicsCommandList* commandList, const wchar_t* name) {
        if (!m_queryHeap) {
            return std::nullopt;
        }
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        ENGINE_ASSERT(name != nullptr, "name is null.");
        FrameRegion& region = *m_regions[m_frameIndex];
        // 番号は atomic で取る（複数のスレッドの束が同時に区切りを始める。7d の ③）。上限を超えた番号は記録しない
        const std::uint32_t section = region.m_sectionCount.fetch_add(1, std::memory_order_relaxed);
        if (section >= kMaxSectionsPerFrame) {
            if (!m_hasWarnedFull.exchange(true, std::memory_order_relaxed)) {
                ENGINE_LOG_WARN(std::format("More than {} GPU timing sections are begun in one frame; the rest are not measured.", kMaxSectionsPerFrame));
            }
            return std::nullopt;
        }
        region.m_names[section] = name;
        commandList->EndQuery(m_queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, GetFirstQueryIndex(m_frameIndex) + section * 2);
        return section;
    }

    void GpuTimestampQueries::End(ID3D12GraphicsCommandList* commandList, std::uint32_t section) {
        if (!m_queryHeap) {
            return;
        }
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        ENGINE_ASSERT(section < GetSectionCount(*m_regions[m_frameIndex]), "section is not begun in this frame.");
        commandList->EndQuery(m_queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, GetFirstQueryIndex(m_frameIndex) + section * 2 + 1);
    }

    void GpuTimestampQueries::Resolve(ID3D12GraphicsCommandList* commandList) {
        if (!m_queryHeap) {
            return;
        }
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        FrameRegion& region = *m_regions[m_frameIndex];
        const std::uint32_t sectionCount = GetSectionCount(region);
        if (sectionCount == 0) {
            return;
        }
        // この組の区画のクエリを、同じ並びで読み戻しのバッファの同じ位置へ写す（GPU が区切りの終わりまで実行した後に書く。読むのはフェンスの後）
        const std::uint32_t first = GetFirstQueryIndex(m_frameIndex);
        commandList->ResolveQueryData(m_queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, first, sectionCount * 2, m_readbackBuffer.Get(), kBytesPerQuery * first);
        region.m_isResolved = true;
    }

    void GpuTimestampQueries::ReadResults(std::uint32_t frameIndex, std::vector<GpuTimingResult>& outResults) {
        if (!m_queryHeap) {
            return;
        }
        ENGINE_ASSERT(frameIndex < m_regions.size(), "frameIndex is out of range.");
        FrameRegion& region = *m_regions[frameIndex];
        if (!region.m_isResolved) {
            return;
        }
        region.m_isResolved = false;
        const std::uint32_t sectionCount = GetSectionCount(region);
        // 読むのはこの組の区画だけ（ほかの組の区画は GPU が書いている途中かもしれない）。Map の範囲をその区画に限る
        const std::size_t begin = static_cast<std::size_t>(kBytesPerQuery * GetFirstQueryIndex(frameIndex));
        const std::size_t end = begin + static_cast<std::size_t>(kBytesPerQuery * sectionCount * 2);
        const CD3DX12_RANGE readRange(begin, end);
        void* mapped = nullptr;
        const HRESULT result = m_readbackBuffer->Map(0, &readRange, &mapped);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Resource::Map for the timestamp readback buffer (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return;
        }
        const auto* bytes = static_cast<const std::byte*>(mapped) + begin;
        outResults.reserve(outResults.size() + sectionCount);
        for (std::uint32_t section = 0; section < sectionCount; ++section) {
            std::uint64_t ticks[2] = {};
            std::memcpy(ticks, bytes + static_cast<std::size_t>(kBytesPerQuery * 2 * section), sizeof(ticks));
            if (ticks[1] < ticks[0]) {
                continue; // 読めなかったか、GPU が止まった
            }
            outResults.push_back(GpuTimingResult{ region.m_names[section], static_cast<double>(ticks[1] - ticks[0]) * 1000.0 / static_cast<double>(m_ticksPerSecond) });
        }
        // 読んだだけなので、書いた範囲は空にして Unmap する
        const CD3DX12_RANGE writtenRange(0, 0);
        m_readbackBuffer->Unmap(0, &writtenRange);
    }
} // namespace Engine
