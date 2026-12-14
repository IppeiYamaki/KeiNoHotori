#pragma once

#if ENGINE_DEBUG_TOOLS
namespace Engine {
    class DebugImGuiSystem;
    class Input;

    /// @brief 「窓 > 分析 > 入力の様子」の窓（Unity の Input Debugger。配置の頼み 2026-11-25 の ②）。パッドの 4 つの枠ごとに、つながっているか、押しているボタン、
    ///        スティックとトリガーの値を出す。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。中身は「デバッグ」の窓の▷から移した物。操作の割り当ては「編集 > プロジェクトの設定」の「入力」。
    ///        既定の配置では見る物のタブ（ログと同じ節）。起動時は出さない。
    class InputDebugWindow final {
    public:
        /// @brief 窓の ID（題名の ### の後ろ。imgui.ini の窓の名前と、既定の配置で窓を置くときの名前）。
        static constexpr const char* kWindowId = "Input Debugger";

        /// @param imGuiSystem 言語を読み、窓の既定の場所を登録する（借用。自分より長く生きる）
        /// @param input       パッドを読む（借用。自分より長く生きる）
        InputDebugWindow(DebugImGuiSystem& imGuiSystem, const Input& input);
        InputDebugWindow(const InputDebugWindow&) = delete;
        InputDebugWindow& operator=(const InputDebugWindow&) = delete;

        /// @brief 窓を出す（毎フレーム 1 回。出さない間は何もしない）。
        void Show();

        /// @brief 窓を出すか（メニューの帯の「窓 > 分析 > 入力の様子」と、窓の × で切り替える）。出すときは前に出す。
        void SetEnabled(bool isEnabled);
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        DebugImGuiSystem* m_imGuiSystem = nullptr; ///< 借用
        const Input* m_input = nullptr;            ///< 借用
        bool m_isEnabled = false;                  ///< 窓を出すか
        bool m_isFocusRequested = false;           ///< 次に出すとき前に出す
    };
} // namespace Engine
#endif
