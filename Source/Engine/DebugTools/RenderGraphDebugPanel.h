#pragma once

#if ENGINE_DEBUG_TOOLS
namespace Engine {
    class DebugImGuiSystem;
    class RenderSystem;

    /// @brief Render Graph の窓（後処理の Render Graph のパスの列と、資源ごとの寿命の帯と、グラフが出したバリアの数。Backlog 16）。Application が持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。値は保存しない（窓の位置と大きさだけが imgui.ini に残る）。
    ///        Render Graph の道で描くか（起動の値は settings.json の graphics.renderGraph）を、その回だけ切り替えられる。メインの視点の前のフレームの様子
    ///        （RenderSystem::GetRenderGraphSnapshot）を出す。途中の的の表示で見ている的は、寿命を最後のパスまで延ばした帯を別の色で出す。
    ///        毎フレーム、フレームの流れの窓の後に Application が Show を呼ぶ。起動時は出さない。
    class RenderGraphDebugPanel final {
    public:
        /// @param imGuiSystem  言語を読み、窓の既定の場所（真ん中の下のタブ）を登録する（借用。自分より長く生きる）
        /// @param renderSystem グラフの様子を読み、道を切り替える（借用。自分より長く生きる）
        RenderGraphDebugPanel(DebugImGuiSystem& imGuiSystem, RenderSystem& renderSystem);
        RenderGraphDebugPanel(const RenderGraphDebugPanel&) = delete;
        RenderGraphDebugPanel& operator=(const RenderGraphDebugPanel&) = delete;

        /// @brief 窓を出す（毎フレーム 1 回。DebugImGuiSystem::NewFrame で始めた ImGui のフレームの中で呼ぶ）。
        void Show();

        /// @brief 窓を出すかを切り替える（起動時は false。保存しない）。
        void SetEnabled(bool isEnabled) { m_isEnabled = isEnabled; }
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        DebugImGuiSystem* m_imGuiSystem = nullptr; ///< 借用
        RenderSystem* m_renderSystem = nullptr;    ///< 借用
        bool m_isEnabled = false;                  ///< 窓を出すか
    };
} // namespace Engine
#endif
