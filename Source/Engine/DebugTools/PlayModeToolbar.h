#pragma once

#if ENGINE_DEBUG_TOOLS

#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    class DebugImGuiSystem;
    class EditorIcons;
    class PlayModeState;

    /// @brief Debug の画面の一番上の帯の中身（8c-2b）。真ん中に ▷（再生）、□（停止）、‖（一時停止）、▷|（1 フレーム進める）を並べ、PlayModeState に頼む。
    ///        右の端に、窓の配置の一覧（Unity の右上の Layout。印と今の配置の名前と ▼。9l）を置く。一覧で配置を選ぶ（DebugImGuiSystem::RequestLayout）か、
    ///        「<今の配置> に戻す」で手で動かした窓を戻す（RequestLayoutRebuild。8c-2c の「既定の配置に戻す」の印の役目）。どちらも次のフレームで当たる。
    /// @note  帯の場所は、DebugImGuiSystem::NewFrame が dockspace の前に取る（DebugImGuiSystem::BeginMainToolbar）。Show は、同じ窓に中身を足す。
    ///        ショートカット: Ctrl + P（再生と停止の行き来）、Ctrl + Shift + P（一時停止の行き来）、Ctrl + Alt + P（1 フレーム進める）。ImGui の入力欄を
    ///        使っている間は効かない。どの窓が前でも効く（Game の窓の絵の上でゲームがキーを読んでいる間も）。
    ///        印は、EditorIcons のアイコンの絵で出す（8c-2c。絵が読めていない印は、ImDrawList の三角と四角で描く）。押せない印は暗い色。
    ///        今の状態の印（再生の間の ▷、一時停止の間の ‖）は、押したときの地の色で出す。
    ///        1 フレーム進めるは、一時停止の間だけ、次のフレームの経過時間を固定ステップの 1 回分にする（Time::RequestStep）。
    ///        毎フレーム、ImGui のフレームの中で、Application が Game の窓の前に Show を呼ぶ。
    class PlayModeToolbar final {
    public:
        /// @param imGuiSystem    言語を読み、配置の頼みを出す（借用。自分より長く生きる）
        /// @param icons          帯の印の絵（借用。自分より長く生きる。8c-2c）
        /// @param fixedDeltaTime 1 フレーム進めるで進める時間（秒。ApplicationSettings::m_fixedDeltaTime。固定ステップの 1 回分）
        PlayModeToolbar(DebugImGuiSystem& imGuiSystem, const EditorIcons& icons, float fixedDeltaTime);
        PlayModeToolbar(const PlayModeToolbar&) = delete;
        PlayModeToolbar& operator=(const PlayModeToolbar&) = delete;

        /// @brief 帯に印を出し、押された印とショートカットを state に頼む（ImGui のフレームの中で、毎フレーム 1 回）。頼みは、次のフレームの頭の
        ///        PlayModeState::BeginFrame で効く。
        /// @param state        再生と停止の状態
        /// @param isBarVisible 帯を出すか（DebugImGuiSystem::IsMainToolbarVisible。Game の窓の最大表示で帯も隠すフレームは false で、ショートカットだけを受ける）
        /// @param isInputBlocked 印とショートカットを受けないか（閉じる前と、Scene を切り替える前の確かめの間）
        void Show(PlayModeState& state, bool isBarVisible, bool isInputBlocked);

        /// @brief メニューの帯の「窓 > 配置」の中身（配置の一覧と「<今の配置> に戻す」。右の端の一覧と同じ頼みをする。エンジン化の E0b の問 M4 の A）。
        ///        EditorMenu の項目の m_showContents から、ImGui のメニューの中で呼ぶ。
        void ShowLayoutMenuItems(DebugLanguage language);

    private:
        /// @brief 右の端の配置の一覧（今の行の右の端に寄せる。狭い窓では、今の位置の後ろに続ける。9l）。
        void ShowLayoutMenu(DebugLanguage language);

        DebugImGuiSystem* m_imGuiSystem = nullptr; ///< 借用（言語、配置の頼み）
        const EditorIcons* m_icons = nullptr;      ///< 借用（印の絵）
        float m_fixedDeltaTime = 0.0f;             ///< 1 フレーム進めるで進める時間（秒）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
