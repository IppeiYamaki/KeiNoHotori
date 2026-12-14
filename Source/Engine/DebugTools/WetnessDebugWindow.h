#pragma once

#if ENGINE_DEBUG_TOOLS
namespace Engine {
    class DebugImGuiSystem;
    class Scene;

    /// @brief 「窓 > 分析 > 濡れ」の窓（濡れの仕組みの wt5。問 W5-2 の A）。今の Scene の雨の強さのつまみ（WetnessSystem::SetRainIntensity を直に書く）と、
    ///        動いている Wetness・箱・水面の口の数、流れが on の物の数と頂点の数の合計、GPU の粒（滴としぶき）の生きている数・生めなかった数・当たりの数を出す。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。粒の数は、GpuParticlePass が当たりを読み戻すたびに書く値（数フレーム遅れる）。
    ///        GPU の時間は「プロファイラー」の窓（WetnessFlowPass と GpuParticlePass の行）で見る。起動時は出さない。
    class WetnessDebugWindow final {
    public:
        /// @brief 窓の ID（題名の ### の後ろ。imgui.ini の窓の名前と、既定の配置で窓を置くときの名前）。
        static constexpr const char* kWindowId = "Wetness";

        /// @param imGuiSystem 言語を読み、窓の既定の場所を登録する（借用。自分より長く生きる）
        explicit WetnessDebugWindow(DebugImGuiSystem& imGuiSystem);
        WetnessDebugWindow(const WetnessDebugWindow&) = delete;
        WetnessDebugWindow& operator=(const WetnessDebugWindow&) = delete;

        /// @brief 窓を出す（毎フレーム 1 回。出さない間は何もしない）。scene は今の Scene（無ければ nullptr。その旨を出す）。
        void Show(Scene* scene);

        /// @brief 窓を出すか（メニューの帯の「窓 > 分析 > 濡れ」と、窓の × で切り替える）。出すときは前に出す。
        void SetEnabled(bool isEnabled);
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        DebugImGuiSystem* m_imGuiSystem = nullptr; ///< 借用
        bool m_isEnabled = false;                  ///< 窓を出すか
        bool m_isFocusRequested = false;           ///< 次に出すとき前に出す
    };
} // namespace Engine
#endif
