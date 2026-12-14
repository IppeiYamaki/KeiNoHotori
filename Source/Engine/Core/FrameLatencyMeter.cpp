#include "Engine/Core/FrameLatencyMeter.h"

#include <format>
#include <string>

namespace Engine {
    void FrameLatencyMeter::SetQpcFrequency(std::int64_t frequency) {
        if (frequency > 0) {
            m_qpcFrequency = frequency;
        }
    }

    void FrameLatencyMeter::RecordWait(double milliseconds, bool isTimedOut) {
        m_wait.Push(milliseconds);
        if (isTimedOut) {
            ++m_timeoutCount;
        }
    }

    void FrameLatencyMeter::RecordPresent(std::uint32_t presentId, std::int64_t inputQpc, std::uint64_t fenceValue) {
        // Present しなかったフレーム（番号が前と同じ）は覚えない
        if (presentId == 0 || presentId == m_lastRecordedPresentId) {
            return;
        }
        m_lastRecordedPresentId = presentId;
        m_history[m_next] = Entry{ presentId, inputQpc, fenceValue, true };
        m_next = (m_next + 1) % kHistorySize;
    }

    bool FrameLatencyMeter::ResolveDisplayed(std::uint32_t displayedPresentCount, std::int64_t syncQpc) {
        if (displayedPresentCount == 0 || displayedPresentCount == m_lastDisplayedPresentCount) {
            return false;
        }
        m_lastDisplayedPresentCount = displayedPresentCount;
        for (Entry& entry : m_history) {
            if (entry.m_isValid && entry.m_presentId == displayedPresentCount) {
                entry.m_isValid = false;
                if (syncQpc >= entry.m_inputQpc) {
                    m_latency.Push(ToMilliseconds(syncQpc - entry.m_inputQpc));
                    m_source = FrameLatencySource::DisplayedDxgi;
                    m_framesSinceDisplayed = 0;
                    return true;
                }
                return false;
            }
        }
        return false;
    }

    void FrameLatencyMeter::ResolveCompleted(std::uint64_t completedFence, std::int64_t nowQpc) {
        if (m_source == FrameLatencySource::DisplayedDxgi && ++m_framesSinceDisplayed < kDisplayedStaleFrames) {
            return; // DXGI の値が合っている間は、そちらだけを使う
        }
        for (Entry& entry : m_history) {
            if (entry.m_isValid && entry.m_fenceValue != 0 && entry.m_fenceValue <= completedFence) {
                entry.m_isValid = false;
                if (nowQpc >= entry.m_inputQpc) {
                    m_latency.Push(ToMilliseconds(nowQpc - entry.m_inputQpc));
                    m_source = FrameLatencySource::GpuCompletion;
                }
            }
        }
    }

    void FrameLatencyMeter::Reset() {
        m_history = {};
        m_next = 0;
        m_lastDisplayedPresentCount = 0;
        m_lastRecordedPresentId = 0;
        m_framesSinceDisplayed = 0;
        m_interval.Clear();
        m_wait.Clear();
        m_fenceWait.Clear();
        m_latency.Clear();
        m_timeoutCount = 0;
        m_source = FrameLatencySource::None;
    }

    std::string FrameLatencyMeter::FormatLogLine() const {
        const std::string_view source = m_source == FrameLatencySource::DisplayedDxgi ? "dxgi" : m_source == FrameLatencySource::GpuCompletion ? "fence" : "none";
        return std::format("LATENCY interval={:.3f} wait={:.3f} fence={:.3f} latency={:.3f}/{:.3f} source={} timeouts={}", m_interval.GetAverage(), m_wait.GetAverage(),
            m_fenceWait.GetAverage(), m_latency.GetAverage(), m_latency.GetMax(), source, m_timeoutCount);
    }

    double FrameLatencyMeter::ToMilliseconds(std::int64_t ticks) const {
        return m_qpcFrequency > 0 ? static_cast<double>(ticks) * 1000.0 / static_cast<double>(m_qpcFrequency) : 0.0;
    }
} // namespace Engine
