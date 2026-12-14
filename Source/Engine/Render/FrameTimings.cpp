#include "Engine/Render/FrameTimings.h"

#include <algorithm>
#include <format>

#include "Engine/Utility/StringConvert.h"

namespace Engine {
    void RollingTimingStat::Push(double value) {
        m_values[m_next] = value;
        m_next = (m_next + 1) % kWindowSize;
        m_count = std::min(m_count + 1, kWindowSize);
        m_last = value;
    }

    void RollingTimingStat::Clear() {
        m_values.fill(0.0);
        m_next = 0;
        m_count = 0;
        m_last = 0.0;
    }

    double RollingTimingStat::GetAverage() const {
        if (m_count == 0) {
            return 0.0;
        }
        double sum = 0.0;
        for (std::size_t index = 0; index < m_count; ++index) {
            sum += m_values[index];
        }
        return sum / static_cast<double>(m_count);
    }

    double RollingTimingStat::GetMax() const {
        if (m_count == 0) {
            return 0.0;
        }
        double max = m_values[0];
        for (std::size_t index = 1; index < m_count; ++index) {
            max = std::max(max, m_values[index]);
        }
        return max;
    }

    FrameTimingSection& FrameTimings::FindOrAddSection(std::wstring_view name) {
        for (FrameTimingSection& section : m_sections) {
            if (section.m_wideName == name) {
                return section;
            }
        }
        // 区切りは 30 ほど（描画の区切りと、DOD-1 の ① の World の段）で、名前は毎フレーム同じなので、作るのは最初の数フレームだけ（表示用の UTF-8 もそのときに作る）
        FrameTimingSection& section = m_sections.emplace_back();
        section.m_wideName = name;
        section.m_name = WideToUtf8(name);
        return section;
    }

    void FrameTimings::AddCpu(std::wstring_view name, double milliseconds) {
        FrameTimingSection& section = FindOrAddSection(name);
        section.m_cpu.Push(milliseconds);
        section.m_hasCpuValueThisFrame = true;
    }

    void FrameTimings::AddCpu(std::span<const FrameTimingSample> samples) {
        for (const FrameTimingSample& sample : samples) {
            if (sample.m_name != nullptr) {
                AddCpu(sample.m_name, sample.m_milliseconds);
            }
        }
    }

    void FrameTimings::AddGpu(std::wstring_view name, double milliseconds) {
        FrameTimingSection& section = FindOrAddSection(name);
        section.m_gpu.Push(milliseconds);
        section.m_hasGpuValueThisFrame = true;
    }

    void FrameTimings::EndFrame() {
        ++m_frameCount;
        const bool isWarmedUp = m_frameCount > kWarmUpFrames;
        for (FrameTimingSection& section : m_sections) {
            if (isWarmedUp && section.m_hasCpuValueThisFrame) {
                section.m_runCpuSum += section.m_cpu.GetLast();
                ++section.m_runCpuCount;
            }
            if (isWarmedUp && section.m_hasGpuValueThisFrame) {
                section.m_runGpuSum += section.m_gpu.GetLast();
                ++section.m_runGpuCount;
            }
            section.m_hasCpuValueThisFrame = false;
            section.m_hasGpuValueThisFrame = false;
        }
    }

    std::string FrameTimings::DescribeRunAverages() const {
        if (m_frameCount == 0) {
            return {};
        }
        if (m_frameCount <= kWarmUpFrames) {
            return std::format("Frame timings: only {} frames were drawn; no average because the first {} frames are excluded.", m_frameCount, kWarmUpFrames);
        }
        std::string cpu;
        std::string gpu;
        for (const FrameTimingSection& section : m_sections) {
            if (section.m_runCpuCount > 0) {
                cpu += std::format("{}{} {:.2f}", cpu.empty() ? "" : ", ", section.m_name, section.m_runCpuSum / static_cast<double>(section.m_runCpuCount));
            }
            if (section.m_runGpuCount > 0) {
                gpu += std::format("{}{} {:.2f}", gpu.empty() ? "" : ", ", section.m_name, section.m_runGpuSum / static_cast<double>(section.m_runGpuCount));
            }
        }
        return std::format("Frame timings (average in ms over {} frames after the first {}): cpu: {}; gpu: {}", m_frameCount - kWarmUpFrames, kWarmUpFrames, cpu.empty() ? "-" : cpu,
            gpu.empty() ? "-" : gpu);
    }

    void FrameTimings::Clear() {
        m_sections.clear();
        m_frameCount = 0;
    }
} // namespace Engine
