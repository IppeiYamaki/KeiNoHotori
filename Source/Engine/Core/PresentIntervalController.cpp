#include "Engine/Core/PresentIntervalController.h"

#include <algorithm>
#include <cstddef>

namespace Engine {
    void PresentIntervalController::SetMode(int mode) {
        const int next = mode >= kModeAuto && mode <= kModeHalf ? mode : kModeAuto;
        if (next == m_mode) {
            return;
        }
        m_mode = next;
        ResetMeasurements();
        m_interval = m_mode == kModeHalf ? 2u : 1u;
        m_hasChanged = false;
        m_switchedAt = -1.0e9;
        m_returnedAt = -1.0e9;
        m_holdUntil = -1.0e9;
    }

    std::uint32_t PresentIntervalController::Update(double costMilliseconds, unsigned int refreshRate, double nowSeconds) {
        m_hasChanged = false;
        const unsigned int rate = refreshRate != 0 ? refreshRate : kFallbackRefreshRate;
        if (rate != m_refreshRate) {
            // 別の画面へ動いたか、画面の設定が変わった。前の画面で測った重さは比べられないので捨てる
            m_refreshRate = rate;
            m_refreshPeriod = 1000.0 / static_cast<double>(rate);
            ResetMeasurements();
        }
        if (m_mode == kModeEvery) {
            m_interval = 1;
            return m_interval;
        }
        if (m_mode == kModeHalf) {
            m_interval = 2;
            return m_interval;
        }
        // 自動。遅い画面では 2 にしない（2 にしていたら、すぐ 1 に戻す）
        if (rate < kMinRefreshRateForHalf) {
            if (m_interval != 1) {
                SwitchTo(1, 0.0, nowSeconds);
            }
            return m_interval;
        }
        // 測れないフレームと、読み込みの止まりのような長いフレームは数えない
        if (costMilliseconds <= 0.0 || costMilliseconds > m_refreshPeriod * kLongFrameRatio) {
            return m_interval;
        }
        m_costs[m_costNext] = costMilliseconds;
        m_costNext = (m_costNext + 1) % kUpWindow;
        m_costCount = std::min(m_costCount + 1, kUpWindow);

        if (m_interval == 1) {
            if (m_costCount < kDownWindow) {
                return m_interval;
            }
            std::uint32_t misses = 0;
            double sum = 0.0;
            for (std::uint32_t k = 0; k < kDownWindow; ++k) {
                const double cost = m_costs[(m_costNext + kUpWindow - 1 - k) % kUpWindow];
                sum += cost;
                misses += cost > m_refreshPeriod * kDownCostRatio ? 1u : 0u;
            }
            if (misses > kDownMissLimit) {
                // 1 に戻してすぐまた下がるなら、しばらく 2 のままにする（行き来で引っかかりが増えないように）
                if (nowSeconds - m_returnedAt <= kFlapSeconds) {
                    m_holdUntil = nowSeconds + kHoldSeconds;
                }
                SwitchTo(2, sum / static_cast<double>(kDownWindow), nowSeconds);
            }
            return m_interval;
        }
        // 2 → 1: 2 にしてからしばらく後で、直近の窓の重さが十分に軽い
        if (m_costCount < kUpWindow || nowSeconds - m_switchedAt <= kUpDelaySeconds || nowSeconds < m_holdUntil) {
            return m_interval;
        }
        const double p95 = PercentileOfUpWindow(0.95);
        if (p95 <= m_refreshPeriod * kUpCostRatio) {
            m_returnedAt = nowSeconds;
            SwitchTo(1, p95, nowSeconds);
        }
        return m_interval;
    }

    void PresentIntervalController::ResetMeasurements() {
        m_costCount = 0;
        m_costNext = 0;
    }

    void PresentIntervalController::SwitchTo(std::uint32_t interval, double decisionCost, double nowSeconds) {
        m_interval = interval;
        m_switchedAt = nowSeconds;
        m_lastDecisionCost = decisionCost;
        m_hasChanged = true;
        ResetMeasurements(); // 間隔を変えると GPU と CPU の重さも変わる（時計が下がるなど）ので、測り直す
    }

    double PresentIntervalController::PercentileOfUpWindow(double fraction) const {
        if (m_costCount == 0) {
            return 0.0;
        }
        // 毎フレーム呼ぶので、ヒープを使わずに写しを並べる
        std::array<double, kUpWindow> sorted = m_costs;
        const auto end = sorted.begin() + static_cast<std::ptrdiff_t>(m_costCount);
        const std::size_t index = std::min<std::size_t>(m_costCount - 1, static_cast<std::size_t>(fraction * static_cast<double>(m_costCount)));
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(index), end);
        return sorted[index];
    }
} // namespace Engine
