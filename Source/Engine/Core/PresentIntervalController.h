#pragma once

#include <array>
#include <cstdint>

namespace Engine {
    /// @brief VSync のときの Present の同期の間隔（画面の書き換えの何回に 1 回出すか）を、フレームの重さから決める部品（settings.json の graphics.presentInterval）。
    /// @note  1 回の書き換え（144 Hz なら 6.94 ms）に間に合わないフレームが混ざると、画面に出る長さが 1 回分と 2 回分で混ざり、動きが一定の間で引っかかって見える。
    ///        自動では、間に合わない間だけ 2 にして（144 Hz なら 72 fps）、出る長さをそろえる。値だけの計算で、D3D12 と窓を知らない（Application が毎フレーム
    ///        重さと画面の Hz を渡し、返った間隔を GraphicsDevice::SetPresentInterval に渡す）。
    ///        - 重さ: そのフレームの GPU の時間と CPU の仕事の時間（待ちを除く）の大きいほう（ms。0 以下は「測れない」で数えない）。
    ///        - 1 → 2: 直近 kDownWindow フレームのうち、重さが T × kDownCostRatio を超えたフレームが kDownMissLimit より多い（T は 1 回の書き換えの長さ）。
    ///        - 2 → 1: 2 にしてから kUpDelaySeconds より後で、直近 kUpWindow フレームの重さの 95 パーセンタイルが T × kUpCostRatio 以下。
    ///        - 行き来を抑える: 1 に戻してから kFlapSeconds 以内にまた 2 になったら、次の kHoldSeconds は 1 に戻さない。
    ///        - 重さが T × kLongFrameRatio を超えるフレーム（場面の読み込みの止まりなど）は数えない。
    ///        - 書き換えが kMinRefreshRateForHalf Hz より遅い画面（60 Hz など）では 2 にしない（30 fps になるため）。
    class PresentIntervalController final {
    public:
        static constexpr int kModeAuto = 0;       ///< 自動（settings.json の 0）
        static constexpr int kModeEvery = 1;      ///< いつも毎回の書き換え
        static constexpr int kModeHalf = 2;       ///< いつも 2 回に 1 回
        static constexpr std::uint32_t kDownWindow = 60;
        static constexpr std::uint32_t kDownMissLimit = 6;
        static constexpr double kDownCostRatio = 0.95;
        static constexpr std::uint32_t kUpWindow = 120;
        static constexpr double kUpCostRatio = 0.90; ///< 2 の間は GPU と CPU の時計が下がって重さが 1.4〜2 倍に見えるので、0.80 では軽い場面でも戻れなかった（2026-11-28 の実機の測り）
        static constexpr double kUpDelaySeconds = 2.0;
        static constexpr double kFlapSeconds = 5.0;
        static constexpr double kHoldSeconds = 30.0;
        static constexpr double kLongFrameRatio = 4.0;
        static constexpr unsigned int kMinRefreshRateForHalf = 90;
        static constexpr unsigned int kFallbackRefreshRate = 60; ///< 画面の Hz が取れない（0）ときにみなす値

        /// @brief 選び（kModeAuto・kModeEvery・kModeHalf。範囲の外は自動）を変える。自動へ変えたときは、測りを捨てて 1 から始める。
        void SetMode(int mode);
        [[nodiscard]] int GetMode() const { return m_mode; }

        /// @brief 1 フレーム分の重さを入れ、次の Present の同期の間隔（1 か 2）を返す。
        /// @param costMilliseconds そのフレームの重さ（ms。0 以下は数えない）
        /// @param refreshRate      窓のある画面の書き換えの速さ（Hz。0 は kFallbackRefreshRate とみなす）。変わったら測りを捨てる
        /// @param nowSeconds       今の時刻（秒。増える一方の時計）
        std::uint32_t Update(double costMilliseconds, unsigned int refreshRate, double nowSeconds);

        /// @brief 今の同期の間隔（1 か 2）。
        [[nodiscard]] std::uint32_t GetInterval() const { return m_interval; }

        /// @brief 直近の Update で自動が間隔を変えたか（Application が Info で 1 行出す）。
        [[nodiscard]] bool HasChangedThisUpdate() const { return m_hasChanged; }

        /// @brief 自動が間隔を変えたときの判断の値（1 → 2 なら直近の窓の重さの平均、2 → 1 なら 95 パーセンタイル。ms）と、1 回の書き換えの長さ（ms）。
        [[nodiscard]] double GetLastDecisionCostMilliseconds() const { return m_lastDecisionCost; }
        [[nodiscard]] double GetRefreshPeriodMilliseconds() const { return m_refreshPeriod; }

    private:
        void ResetMeasurements();
        void SwitchTo(std::uint32_t interval, double decisionCost, double nowSeconds);
        [[nodiscard]] double PercentileOfUpWindow(double fraction) const;

        int m_mode = kModeAuto;
        std::uint32_t m_interval = 1;
        unsigned int m_refreshRate = 0;  ///< 測りに使っている画面の Hz（0 はまだ無い）
        double m_refreshPeriod = 1000.0 / kFallbackRefreshRate;
        std::array<double, kUpWindow> m_costs{}; ///< 直近の重さ（輪。1 → 2 は後ろの kDownWindow 個、2 → 1 は全部を見る）
        std::uint32_t m_costCount = 0;   ///< 輪に入っている数（最大 kUpWindow）
        std::uint32_t m_costNext = 0;    ///< 次に書く輪の番号
        double m_switchedAt = -1.0e9;    ///< 最後に間隔を変えた時刻（秒）
        double m_returnedAt = -1.0e9;    ///< 最後に 2 → 1 に戻した時刻（秒）
        double m_holdUntil = -1.0e9;     ///< この時刻（秒）までは 1 に戻さない
        double m_lastDecisionCost = 0.0;
        bool m_hasChanged = false;
    };
} // namespace Engine
