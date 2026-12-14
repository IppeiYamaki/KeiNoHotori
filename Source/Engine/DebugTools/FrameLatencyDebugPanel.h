#pragma once

#if ENGINE_DEBUG_TOOLS
namespace Engine {
    class DebugImGuiSystem;
    class FrameLatencyMeter;
    class GraphicsDevice;

    /// @brief フレームの流れの窓（入力の遅れを抑える DXGI のフレーム待機の様子。Backlog 14）。Application が持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。値は保存しない（窓の位置と大きさだけが imgui.ini に残る）。
    ///        待機の有無（settings.json の graphics.frameLatencyWaitable。次の起動から効く）、最大の先行フレーム数（1〜3。ここで変えられ、すぐ効く）、VSync、
    ///        待機で待った時間・フェンスで待った時間・入力から表示までの遅れ（直近の平均と最大。遅れをどこから取ったか）・念のための上限で抜けた数を出す。
    ///        毎フレーム、VRAM の窓の後に Application が Show を呼ぶ。起動時は出さない。
    class FrameLatencyDebugPanel final {
    public:
        /// @param imGuiSystem 言語を読み、窓の既定の場所（真ん中の下のタブ）を登録する（借用。自分より長く生きる）
        /// @param device      待機の様子を読み、先行フレーム数を変える（借用。自分より長く生きる）
        /// @param meter       測りを読み、先行フレーム数を変えたら消す（借用。自分より長く生きる）
        FrameLatencyDebugPanel(DebugImGuiSystem& imGuiSystem, GraphicsDevice& device, FrameLatencyMeter& meter);
        FrameLatencyDebugPanel(const FrameLatencyDebugPanel&) = delete;
        FrameLatencyDebugPanel& operator=(const FrameLatencyDebugPanel&) = delete;

        /// @brief 窓を出す（毎フレーム 1 回。DebugImGuiSystem::NewFrame で始めた ImGui のフレームの中で呼ぶ）。
        void Show();

        /// @brief 窓を出すかを切り替える（起動時は false。保存しない）。
        void SetEnabled(bool isEnabled) { m_isEnabled = isEnabled; }
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        DebugImGuiSystem* m_imGuiSystem = nullptr; ///< 借用
        GraphicsDevice* m_device = nullptr;        ///< 借用
        FrameLatencyMeter* m_meter = nullptr;      ///< 借用
        bool m_isEnabled = false;                  ///< 窓を出すか
    };
} // namespace Engine
#endif
