#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "Engine/Render/FrameTimings.h"

namespace Engine {
    /// @brief 入力から表示までの遅れの値をどこから取ったか（フレームの流れの窓に出す。Backlog 14）。
    enum class FrameLatencySource : std::uint8_t {
        None,           ///< まだ無い
        DisplayedDxgi,  ///< 入力を読んだ時刻 → 画面に出た時刻（IDXGISwapChain::GetFrameStatistics の SyncQPCTime。代わりの指標の本命）
        GpuCompletion,  ///< 入力を読んだ時刻 → そのフレームのフェンスが済んだのを CPU が見た時刻（DXGI の値が無いときの代わり。画面に出るまでの分は入らない）
    };

    /// @brief フレームの流れの測り（Backlog 14 の V14 ③）。Application が持ち、毎フレーム、待機の待ち・フェンスの待ち・入力から表示までの遅れを入れる。
    /// @note  D3D12 と DXGI に触れない（値は Application が GraphicsDevice から読んで渡す）。時刻は QueryPerformanceCounter の値（Hz は SetQpcFrequency）。
    ///        遅れは Present の番号（IDXGISwapChain::GetLastPresentCount）ごとに、入力を読んだ時刻とフェンスの値を kHistorySize 個まで覚えて合わせる。
    ///        DXGI の値（ResolveDisplayed）が合っている間はフェンスの代わり（ResolveCompleted）を使わず、kDisplayedStaleFrames フレーム合わなければ代わりに戻る。
    ///        DXGI の値は画面に出た Present だけを引くので、VSync を切って画面の更新より速いと、出なかった Present の分は数えない（遅れは出た物だけの値）。
    class FrameLatencyMeter final {
    public:
        /// @brief 覚えておく Present の数。
        static constexpr std::size_t kHistorySize = 16;

        /// @brief DXGI の値がこのフレーム数のあいだ合わなければ、フェンスの代わりに戻る（表示の切り替えで GetFrameStatistics が取れなくなった時のため）。
        static constexpr std::uint32_t kDisplayedStaleFrames = 60;

        /// @brief QueryPerformanceCounter の Hz（0 以下は無視する）。
        void SetQpcFrequency(std::int64_t frequency);

        /// @brief 待機（待てるスワップチェーンの合図）で待った時間を入れる。
        /// @param isTimedOut 念のための上限で抜けたか（数える）
        void RecordWait(double milliseconds, bool isTimedOut);

        /// @brief フレームの間（前のフレームの頭からこのフレームの頭まで。ms）を入れる。
        void RecordFrameInterval(double milliseconds) { m_interval.Push(milliseconds); }

        /// @brief BeginFrame のフェンスで待った時間を入れる。
        void RecordFenceWait(double milliseconds) { m_fenceWait.Push(milliseconds); }

        /// @brief このフレームの Present を覚える（Present の後に呼ぶ。番号が 0 か、前に覚えた番号と同じなら（Present しなかったフレーム）覚えない）。
        /// @param presentId  GetLastPresentCount の値（このフレームの Present の番号）
        /// @param inputQpc   このフレームの入力を読んだ時刻
        /// @param fenceValue このフレームの終わりのフェンスの値
        void RecordPresent(std::uint32_t presentId, std::int64_t inputQpc, std::uint64_t fenceValue);

        /// @brief DXGI の値で、画面に出た Present の遅れを入れる（同じ presentCount は 1 回だけ）。
        /// @return 覚えていた Present と合ったか
        bool ResolveDisplayed(std::uint32_t displayedPresentCount, std::int64_t syncQpc);

        /// @brief フェンスが completedFence まで済んだのを nowQpc に見たとして、済んだ Present の遅れを入れる（DXGI の値が一度も合っていないときだけ）。
        void ResolveCompleted(std::uint64_t completedFence, std::int64_t nowQpc);

        /// @brief 値を消す（設定を変えた後に、前の値と混ぜないため）。
        void Reset();

        [[nodiscard]] const RollingTimingStat& GetFrameInterval() const { return m_interval; }
        [[nodiscard]] const RollingTimingStat& GetWait() const { return m_wait; }
        [[nodiscard]] const RollingTimingStat& GetFenceWait() const { return m_fenceWait; }
        [[nodiscard]] const RollingTimingStat& GetLatency() const { return m_latency; }
        [[nodiscard]] std::uint64_t GetTimeoutCount() const { return m_timeoutCount; }
        [[nodiscard]] FrameLatencySource GetSource() const { return m_source; }

        /// @brief 測りの 1 行（ファイルのログに書く。LT の measure_v14.sh が読む形）。
        /// @note  形: `LATENCY interval=<平均 ms> wait=<平均 ms> fence=<平均 ms> latency=<平均 ms>/<最大 ms> source=<none|dxgi|fence> timeouts=<数>`。
        [[nodiscard]] std::string FormatLogLine() const;

    private:
        struct Entry {
            std::uint32_t m_presentId = 0;
            std::int64_t m_inputQpc = 0;
            std::uint64_t m_fenceValue = 0;
            bool m_isValid = false;
        };

        [[nodiscard]] double ToMilliseconds(std::int64_t ticks) const;

        std::array<Entry, kHistorySize> m_history{}; ///< 覚えた Present（m_next の位置に次を書く）
        std::size_t m_next = 0;
        std::int64_t m_qpcFrequency = 0;
        std::uint32_t m_lastDisplayedPresentCount = 0;
        std::uint32_t m_lastRecordedPresentId = 0;   ///< 最後に覚えた Present の番号（同じ番号は覚えない）
        std::uint32_t m_framesSinceDisplayed = 0;    ///< DXGI の値が最後に合ってからの ResolveCompleted の呼び出しの数
        RollingTimingStat m_interval;
        RollingTimingStat m_wait;
        RollingTimingStat m_fenceWait;
        RollingTimingStat m_latency;
        std::uint64_t m_timeoutCount = 0;
        FrameLatencySource m_source = FrameLatencySource::None;
    };
} // namespace Engine
