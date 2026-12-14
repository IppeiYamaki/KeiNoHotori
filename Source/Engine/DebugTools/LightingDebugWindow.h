#pragma once

#if ENGINE_DEBUG_TOOLS
namespace Engine {
    class DebugImGuiSystem;
    class RenderSystem;

    /// @brief 「窓 > 描画 > 光」の窓（Unity の Window > Rendering > Lighting。配置の頼み 2026-11-25 の ②）。点光源とスポットの光の箱の切り替えと、視点ごとの数
    ///        （9e5a）を出す。光の数を色で見るのは、Game と Scene の窓の「表示」の一覧。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。中身は「デバッグ」の窓の▷から移した物。数は、最後の Draw（1 つ前のフレーム）が書いた値（描かなかった
    ///        視点は 0）。CPU の時間は、プロファイラーの区切り PunctualLights に出る。既定の配置ではインスペクターの隣のタブ（Unity と同じ）。起動時は出さない。
    class LightingDebugWindow final {
    public:
        /// @brief 窓の ID（題名の ### の後ろ。imgui.ini の窓の名前と、既定の配置で窓を置くときの名前）。
        static constexpr const char* kWindowId = "Lighting";

        /// @param imGuiSystem  言語を読み、窓の既定の場所を登録する（借用。自分より長く生きる）
        /// @param renderSystem 切り替えと数の持ち主（借用。自分より長く生きる）
        LightingDebugWindow(DebugImGuiSystem& imGuiSystem, RenderSystem& renderSystem);
        LightingDebugWindow(const LightingDebugWindow&) = delete;
        LightingDebugWindow& operator=(const LightingDebugWindow&) = delete;

        /// @brief 窓を出す（毎フレーム 1 回。出さない間は何もしない）。
        void Show();

        /// @brief 窓を出すか（メニューの帯の「窓 > 描画 > 光」と、窓の × で切り替える）。出すときは前に出す。
        void SetEnabled(bool isEnabled);
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        DebugImGuiSystem* m_imGuiSystem = nullptr; ///< 借用
        RenderSystem* m_renderSystem = nullptr;    ///< 借用
        bool m_isEnabled = false;                  ///< 窓を出すか
        bool m_isFocusRequested = false;           ///< 次に出すとき前に出す
    };
} // namespace Engine
#endif
