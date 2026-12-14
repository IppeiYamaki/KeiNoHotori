#include "Engine/Graphics/DeferredReleaseQueue.h"

#include <algorithm>
#include <utility>

namespace Engine {
    void DeferredReleaseQueue::Push(Microsoft::WRL::ComPtr<IUnknown> object, std::uint64_t fenceValue, std::uint64_t bytes) {
        if (!object) {
            return;
        }
        m_entries.push_back(Entry{ std::move(object), fenceValue, bytes });
        m_bytes += bytes;
        m_peakCount = std::max(m_peakCount, m_entries.size());
        m_peakBytes = std::max(m_peakBytes, m_bytes);
    }

    std::size_t DeferredReleaseQueue::Collect(std::uint64_t completedValue) {
        std::size_t released = 0;
        while (!m_entries.empty() && m_entries.front().m_fenceValue <= completedValue) {
            m_bytes -= std::min(m_bytes, m_entries.front().m_bytes);
            m_entries.pop_front(); // ComPtr のデストラクタが Release する
            ++released;
        }
        return released;
    }

    void DeferredReleaseQueue::CollectAll() {
        m_entries.clear();
        m_bytes = 0;
    }

    void DeferredReleaseQueue::Abandon() {
        for (Entry& entry : m_entries) {
            (void)entry.m_object.Detach(); // Release しない
        }
        m_entries.clear();
        m_bytes = 0;
    }

    void DeferredReleaseQueue::ResetPeaks() {
        m_peakCount = m_entries.size();
        m_peakBytes = m_bytes;
    }
} // namespace Engine
