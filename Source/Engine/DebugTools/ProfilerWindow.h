#pragma once

#if ENGINE_DEBUG_TOOLS
namespace Engine {
    class DebugImGuiSystem;
    class Input;
    class RenderSystem;

    /// @brief 「窓 > 分析 > プロファイラー」の窓（Unity の Profiler。配置の頼み 2026-11-25 の ②）。頭に FPS と ImGui がキーボードを使っているかの行、その下に描画の時間の
    ///        切り替え（計算のキュー、並べた記録、視錐台のカリング）と、区切りごとの CPU の記録の時間と GPU の時間の表（直近の窓の平均と最大。7d）を出す。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。中身は「デバッグ」の窓の▷から移した物で、値と働きは変えない。CPU の値はこのフレーム、GPU の値は
    ///        同じ番号の組を最後に使ったフレーム（GraphicsDevice::kFrameCount フレーム前）の同じ区切りの値。既定の配置では見る物のタブ（ログと同じ節）。起動時は出さない。
    class ProfilerWindow final {
    public:
        /// @brief 窓の ID（題名の ### の後ろ。imgui.ini の窓の名前と、既定の配置で窓を置くときの名前）。
        static constexpr const char* kWindowId = "Profiler";

        /// @param imGuiSystem  言語を読み、窓の既定の場所を登録する（借用。自分より長く生きる）
        /// @param input        ImGui がキーボードを使っているかを読む（借用。自分より長く生きる）
        /// @param renderSystem 描画の時間と切り替えの持ち主（借用。自分より長く生きる）
        ProfilerWindow(DebugImGuiSystem& imGuiSystem, const Input& input, RenderSystem& renderSystem);
        ProfilerWindow(const ProfilerWindow&) = delete;
        ProfilerWindow& operator=(const ProfilerWindow&) = delete;

        /// @brief 窓を出す（毎フレーム 1 回。出さない間は何もしない）。
        void Show();

        /// @brief 窓を出すか（メニューの帯の「窓 > 分析 > プロファイラー」と、窓の × で切り替える）。出すときは前に出す。
        void SetEnabled(bool isEnabled);
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        DebugImGuiSystem* m_imGuiSystem = nullptr; ///< 借用
        const Input* m_input = nullptr;            ///< 借用
        RenderSystem* m_renderSystem = nullptr;    ///< 借用
        bool m_isEnabled = false;                  ///< 窓を出すか
        bool m_isFocusRequested = false;           ///< 次に出すとき前に出す
    };
} // namespace Engine
#endif
