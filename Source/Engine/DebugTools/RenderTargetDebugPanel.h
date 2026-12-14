#pragma once

#if ENGINE_DEBUG_TOOLS
namespace Engine {
    class DebugImGuiSystem;
    class RenderSystem;

    /// @brief 途中の的を 1 枚ずつ選んで見る窓（「途中の的」。Debug の確かめの道具。9e1 の a⑤）。Application が持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。値は保存しない（窓の位置と大きさだけが imgui.ini に残る）。
    ///        左に的の一覧（RenderSystem::GetDebugTargets。登録した順。頭は RenderSystem が登録する環境の光の 2 行（9e1c の c②）で、その後に的を持つパスが登録した
    ///        メインの視点の物）、右に選んだ的の名前と表示の方式、表示の露出（線形の色）・深度の表示の距離（深度）の欄と、絵（縦横の比を保って窓に合わせる）を出す。
    ///        キューブの行（DebugTargetShape::CubeFaces）は「面」（+X〜-Z）の欄と面の絵の向きの文を、ミップが 2 つ以上の行は「ミップ」の欄を、表示の露出に倍率を
    ///        掛ける行（球面調和）はその倍率を出す（欄は行の動かない値だけで組み、m_find は呼ばない）。
    ///        選んだ的は、そのフレームの Draw で DebugTargetViewPass が 8 ビットの表示用の的に写し、同じフレームの ImGuiPass が、その表示用の的を ImGui::Image で描く
    ///        （出すかどうかは、前のフレームに写せたか（RenderSystem::FindDebugTargetViewImage）で決める。写していなければ、その旨の文）。
    ///        毎フレーム、AssetDebugPanel::Show の後に Application が Show を呼ぶ（頼みを RenderSystem::SetDebugTargetViewRequest に入れる。閉じている間は
    ///        番号 -1 で、パスは何もしない。ほかのタブの裏の間と、的を選んでいない間も同じ）。起動時から出す（4 列の配置では Scene の隣のタブ。配置の頼み 2026-11-25）。
    class RenderTargetDebugPanel final {
    public:
        /// @param imGuiSystem  言語を読み、窓の既定の場所（Scene の隣のタブ。従来の配置では真ん中の下。資産とログとタブで並ぶ）を登録する（借用。自分より長く生きる）
        /// @param renderSystem 的の一覧と写した絵を読み、頼みを入れる（借用。自分より長く生きる）
        RenderTargetDebugPanel(DebugImGuiSystem& imGuiSystem, RenderSystem& renderSystem);
        RenderTargetDebugPanel(const RenderTargetDebugPanel&) = delete;
        RenderTargetDebugPanel& operator=(const RenderTargetDebugPanel&) = delete;

        /// @brief 窓を出し、このフレームの頼みを入れる（毎フレーム 1 回。DebugImGuiSystem::NewFrame で始めた ImGui のフレームの中で、RenderSystem::Draw の前に呼ぶ）。
        void Show();

        /// @brief 窓を出すかを切り替える（起動時は true。保存しない）。
        void SetEnabled(bool isEnabled) { m_isEnabled = isEnabled; }
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        DebugImGuiSystem* m_imGuiSystem = nullptr; ///< 借用
        RenderSystem* m_renderSystem = nullptr;    ///< 借用
        int m_selectedIndex = -1;                  ///< 選んだ的（一覧の番号。-1 は選んでいない）
        float m_exposure = 1.0f;                   ///< 線形の色の表示の露出
        float m_depthRange = 50.0f;                ///< 深度の表示の距離（m）
        int m_cubeFace = 0;                        ///< 選んだキューブの面（kDebugTargetCubeFaceNames の番号。行を替えても覚える）
        int m_mipLevel = 0;                        ///< 選んだミップ（行を替えても覚え、行のミップの数に収めて使う）
        bool m_isEnabled = true;                   ///< 窓を出すか
    };
} // namespace Engine
#endif
