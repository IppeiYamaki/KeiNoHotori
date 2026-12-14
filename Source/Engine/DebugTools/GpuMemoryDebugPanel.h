#pragma once

#if ENGINE_DEBUG_TOOLS
#include <chrono>
#include <optional>

#include "Engine/Graphics/GpuMemoryCounters.h"

namespace Engine {
    class DebugImGuiSystem;
    class GraphicsDevice;

    /// @brief GPU のメモリーの窓（「VRAM」。Backlog 13）。Application が持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。値は保存しない（窓の位置と大きさだけが imgui.ini に残る）。0.5 秒ごとに値を読み直す。
    ///        上に OS の値（DXGI の QueryVideoMemoryInfo。ローカルと非ローカルの使用と予算と % の棒。予算の 90% を超えたら黄、100% を超えたら赤）、
    ///        中にエンジンの見積もり（GpuMemoryTracker が数えた種類ごとの大きさ・数・最大）と遅延解放の待ち、下に「OS の使用 − 見積もり」の差と判定
    ///        （EvaluateGpuMemoryGap）を出す。自動の退避はしない（観測だけ）。毎フレーム、途中の的の窓の後に Application が Show を呼ぶ。起動時は出さない。
    class GpuMemoryDebugPanel final {
    public:
        /// @param imGuiSystem 言語を読み、窓の既定の場所（真ん中の下のタブ）を登録する（借用。自分より長く生きる）
        /// @param device      OS の値と遅延解放の値を読む（借用。自分より長く生きる）
        GpuMemoryDebugPanel(DebugImGuiSystem& imGuiSystem, GraphicsDevice& device);
        GpuMemoryDebugPanel(const GpuMemoryDebugPanel&) = delete;
        GpuMemoryDebugPanel& operator=(const GpuMemoryDebugPanel&) = delete;

        /// @brief 窓を出す（毎フレーム 1 回。DebugImGuiSystem::NewFrame で始めた ImGui のフレームの中で呼ぶ）。
        void Show();

        /// @brief 窓を出すかを切り替える（起動時は false。保存しない）。
        void SetEnabled(bool isEnabled) { m_isEnabled = isEnabled; }
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        /// @brief 値を読み直す。
        void Refresh();

        DebugImGuiSystem* m_imGuiSystem = nullptr;                                   ///< 借用
        GraphicsDevice* m_device = nullptr;                                          ///< 借用
        GpuMemorySnapshot m_snapshot;                                                ///< 読んだ見積もり
        DeferredReleaseStats m_deferred;                                             ///< 読んだ遅延解放の値
        VideoMemoryInfo m_videoMemory;                                               ///< 読んだ OS の値
        std::optional<std::chrono::steady_clock::time_point> m_lastRefreshTime;      ///< 最後に読んだ時（無ければ次の Show で読む）
        bool m_isEnabled = false;                                                    ///< 窓を出すか
    };
} // namespace Engine
#endif
