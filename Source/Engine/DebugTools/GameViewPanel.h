#pragma once

#if ENGINE_DEBUG_TOOLS

#include <functional>
#include <string>

#include "Engine/Render/FrameTimings.h"
#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/Vector2.h"

namespace Engine {
    class AudioSystem;
    class DebugImGuiSystem;
    class EditorIcons;
    class GameViewState;
    class RenderQueue;
    class RenderSystem;

    /// @brief Debug の Game の窓（「ゲーム###Game」）。RenderSystem の最後の的（Debug の出力。8c-1）を ImGui::Image で出し、窓の中身の大きさと絵の位置を覚える。Application が持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。既定の配置では真ん中（DebugImGuiSystem::RegisterDefaultDock）。
    ///        絵は最後の的の表示用の SRV（A を 1 に固定。RenderTarget::GetDisplaySrvGpuPointer）で出す（ImGui は SRC_ALPHA で混ぜ、Lit と Toon は A に基本色の A を
    ///        書くので、そのまま出すと窓の下が透ける）。的の大きさで描き、窓の中身より大きい分は窓が切る（境目を動かしたフレームは、中身と的の大きさがずれる。
    ///        Application が次のフレームの頭で、覚えた中身の大きさに出力を合わせる。RenderSystem::ResizeOutput）。
    ///        窓が見えないフレーム（ほかのタブの裏、畳んだ）は中身の大きさを 0 × 0 にし、絵を出さない（Application は出力の大きさを変えず、RenderFrame::m_isMainViewHidden を
    ///        立てるので、RenderSystem::Draw はメインの視点を描かない。撮る頼み（F9）のフレームだけ、前の大きさで描く。8c-2）。
    ///        絵の左上と大きさは、次のフレームの頭で Application がマウスの位置の原点（Input::SetPointerOffset）に、SceneDebugPanel がギズモの画面に使う。
    ///        絵の上にマウスがあるか（上にほかの窓が重なれば外れる）は、毎フレーム DebugImGuiSystem に知らせる（次のフレームのマウスとキーの行き先。8c-1 の問 2）。
    ///        窓の上の帯に、印のボタンを 3 つ置く（8c-2c。どれも保存しない）: Stats（絵の左上に、FPS、フレームの時間（CPU と GPU の Frame）、描く要求の数を重ねる）、
    ///        Gizmos（外すと、Game の窓にはデバッグの線を描かない。Scene の窓には、Scene の窓の下の帯の印で別に出す。8c-2）、音を消す（AudioSystem::SetMuted。
    ///        主の声だけを 0 にし、主の音量の値は変えない）。再生・停止・一時停止・1 フレーム進めるは、画面の一番上の帯（PlayModeToolbar。8c-2b）にある
    ///        （8c-1 の時間の道具は、そちらへ移した）。
    ///        帯の右の「撮る大きさ」（自由 / 1280 × 720 / 1920 × 1080。保存しない）で大きさを決めると、最後の的をその大きさで作り、絵は窓の中身に収まるように
    ///        縮めて真ん中に見せる（F9 の PNG は決めた大きさ。マウスの位置は GetPointerScale で出力の画素に直す。ギズモは見せている大きさで合わせる）。
    ///        最大表示（GameViewState。Application が持ち、フレームの頭で決めた形を Show に渡す）: Show は、ドッキングした「ゲーム###Game」の窓の代わりに、
    ///        保存しない別の窓（題も枠も無い。ドッキングしない）を、画面の作業領域（一番上の帯の下。帯も隠すときは画面の全体）いっぱいに出し、そこに絵を出す
    ///        （ドッキングした窓は、出さない間も元の節に残る。DebugImGuiSystem の注釈）。帯も隠すときは、上の帯も出さない。
    ///        上の帯には、最大表示の印（押すと GameViewState に切り替えを頼む。Shift + Space と同じ）、帯も隠すの印、「再生のとき」の選び（前に出す /
    ///        最大表示 / そのまま。PlayViewMode。imgui.ini の自前の節 [FW12Editor][GameView] の PlayView に残す）も置く。ほかの印と「撮る大きさ」は保存しない。
    ///        RequestFocus で、次の Show の窓を前に出す（「前に出す」の選びで再生に入ったフレームに、Application が頼む。8c-2b）。
    ///        毎フレーム、World::CollectRender と RenderSystem::SetFinalTargetClearColor の後、SceneDebugPanel::Show の前に、Application が Show を呼ぶ。
    ///        絵は、同じフレームの ImGuiPass が最後の的を読む状態にしてから描く（ImGui は描く命令の中に SRV の枡の GPU のハンドルを積むので、Show の後、
    ///        そのフレームの Draw までの間に的を作り直さない）。
    class GameViewPanel final {
    public:
        /// @brief 窓の ID（題名の ### の後ろ。imgui.ini の窓の名前と、既定の配置で窓を置くときの名前）。
        static constexpr const char* kWindowId = "Game";

        /// @brief 窓の題名（日本語は "ゲーム###Game"、英語は "Game"。ID はどちらも kWindowId）。SceneDebugPanel がギズモを足すとき、同じ窓をもう一度 Begin するのに使う。
        /// @param isSceneDirty 今の場面に保存していない変更があるか（題名に * を付ける。ID は変わらない。エンジン化の E2 ⑤）
        [[nodiscard]] static const char* GetWindowTitle(DebugLanguage language, bool isSceneDirty = false);

        /// @brief 今の場面に保存していない変更があるか（題名に * を付ける。Application が毎フレーム渡す。エンジン化の E2 ⑤）。
        void SetSceneDirty(bool isDirty) { m_isSceneDirty = isDirty; }

        /// @brief 絵の左上に重ねる説明の文を作る関数（Game が渡す。撮影用の Scene の見出しとキーの説明と状態。配置の頼み 2026-11-25 の問 D3 の A）。
        ///        空の文を返す間と最大表示の間は、何も重ねず（空の間は上の帯の「説明」の印も出さない）。重ねた文は ImGui の描く列に積むので、F9 の写真（最後の的）には写らない。
        void SetOverlayTextSource(std::function<std::string(DebugLanguage)> source) { m_overlayTextSource = std::move(source); }

        /// @param imGuiSystem  言語を読み、窓の既定の場所を登録し、絵の上にマウスがあるかを知らせる（借用。自分より長く生きる）
        /// @param renderSystem   最後の的と、描画の時間（Stats）を読み、上の帯の「表示」で、メインの視点の材質の値の表示と、途中の的を窓いっぱいに出す頼みを入れる
        ///                     （借用。自分より長く生きる）
        /// @param icons        上の帯の印の絵（借用。自分より長く生きる。8c-2c）
        /// @param audioSystem  上の帯の「音を消す」で、音を消す印を書く（借用。自分より長く生きる。8c-2c）
        /// @param state        最大表示の状態（借用。自分より長く生きる。上の帯の印と選びと、Shift + Space が頼みを出す）
        GameViewPanel(DebugImGuiSystem& imGuiSystem, RenderSystem& renderSystem, const EditorIcons& icons, AudioSystem& audioSystem, GameViewState& state);
        GameViewPanel(const GameViewPanel&) = delete;
        GameViewPanel& operator=(const GameViewPanel&) = delete;

        /// @brief 入力の段（毎フレーム、DebugImGuiSystem::NewFrame の後、InputActions::Update の前に、Application が呼ぶ）。最初の呼び出しで、imgui.ini に残した
        ///        「再生のとき」の選びを GameViewState に当てる（知らない名前は、既定のまま）。Shift + Space（入力欄を使っていない間。Ctrl と Alt を
        ///        押していないとき）で、最大表示の切り替えを GameViewState に頼む（どの窓が前でも効く）。
        /// @return このフレームに Shift + Space を受けたら true（Application が、押した Space を離すまでゲームに渡さない。Input::SuppressKeyUntilReleased）
        [[nodiscard]] bool HandleInput();

        /// @brief 窓を出し（上の帯に表示、Stats、Gizmos、音を消す、最大表示、帯も隠す、再生のとき、撮る大きさ）、中身の大きさと絵の位置を覚え、絵の上にマウスが
        ///        あるかを DebugImGuiSystem に知らせる。「表示」で途中の的を選んでいれば、窓の中身の大きさで写す頼みを RenderSystem に入れ（見えない間は外す）、
        ///        前のフレームに写せた絵を、最後の的の代わりに比を保って出す（写せていなければ最後の的）。
        /// @param queue         このフレームの描く要求（World::CollectRender の後の RenderFrame::m_queue。Stats の数に使う）
        /// @param isMaximized   このフレーム、最大表示か（Application が、フレームの頭で DebugImGuiSystem::SetGameViewMaximized に渡した値と同じ）
        /// @param areBarsHidden このフレーム、上の帯も出さないか（最大表示のときだけ効く）
        void Show(const RenderQueue& queue, bool isMaximized, bool areBarsHidden);

        /// @brief 次の Show で、窓を前に出す（同じ場所のほかのタブの裏にあれば、このタブを前にする。8c-2b）。
        void RequestFocus() { m_isFocusRequested = true; }

        /// @brief 前の Show で覚えた、出力（最後の的）に頼む大きさ（画素。窓が見えないときと、Show の前は 0）。上の帯の「撮る大きさ」が「自由」なら窓の中身の大きさ、
        ///        1280 × 720 か 1920 × 1080 なら、その大きさ（絵は窓の中身に収まるように縮めて見せ、F9 の PNG は決めた大きさになる。保存しない）。
        [[nodiscard]] int GetContentWidth() const { return m_contentWidth; }
        [[nodiscard]] int GetContentHeight() const { return m_contentHeight; }

        /// @brief 前の Show で絵を出したか（窓が見えて、最後の的があった）。
        [[nodiscard]] bool IsImageVisible() const { return m_isImageVisible; }

        /// @brief Game の窓（メインの視点）にデバッグの線を描くか（上の帯の Gizmos。既定は描く。保存しない。Application が RenderFrame に写す。8c-2）。
        [[nodiscard]] bool AreDebugLinesVisible() const { return m_areDebugLinesVisible; }

        /// @brief 最後に絵を出した所の左上（ImGui の座標。multi-viewport を止めているので、窓のクライアント領域の座標と同じ）と、絵の大きさ（見せている大きさ。画素。
        ///        「撮る大きさ」を決めて縮めていなければ、最後の的の大きさと同じ）。
        /// @note  絵を出さなかったフレーム（窓が見えない）は、前に出した値のまま。Show の前は (0, 0)。
        [[nodiscard]] const Vector2& GetImageOrigin() const { return m_imageOrigin; }
        [[nodiscard]] const Vector2& GetImageSize() const { return m_imageSize; }

        /// @brief マウスの位置を、見せている絵の画素から出力（最後の的）の画素に直す倍率（的の大きさ ÷ 見せている大きさ。縮めていなければ (1, 1)）。
        [[nodiscard]] const Vector2& GetPointerScale() const { return m_pointerScale; }

    private:
        bool m_isSceneDirty = false; ///< 保存していない変更があるか（SetSceneDirty）
        /// @brief 上の帯（表示、Stats、Gizmos、音を消す（8c-2c）、最大表示、帯も隠す、再生のとき、撮る大きさ）を出す。
        /// @param isMaximized このフレーム、最大表示か（最大表示の印を、押したときの地の色で出す）
        void ShowToolbar(DebugLanguage language, bool isMaximized);

        /// @brief 絵の左上に、FPS、フレームの時間（CPU と GPU の Frame）、描く要求の数（LOD の段を使う物があれば、段ごとの要求の数も。DOD-2a の ③）を
        ///        重ねる（Stats。8c-2c）。部品を置かず、窓の描く列に地と字を描く
        ///        （絵の上にマウスがあるかと、絵の上の取り合いは変わらない）。
        /// @return 地の下の端の y（ImGui の座標。説明の文をその下に重ねる）
        float ShowStats(const RenderQueue& queue, DebugLanguage language) const;

        /// @brief 絵の左上（top の下）に、説明の文を重ねる（Stats と同じ地と字）。
        void ShowOverlayText(const std::string& text, float top) const;

        /// @brief 上の帯の左の端の「表示」の一覧と、途中の的を選んでいる間の「調整」（露出、深度の距離、キューブの面、ミップ）を出す（表示の形）。
        void ShowViewMode(DebugLanguage language);

        DebugImGuiSystem* m_imGuiSystem = nullptr;    ///< 借用（言語。絵の上にマウスがあるかを知らせる）
        RenderSystem* m_renderSystem = nullptr;       ///< 借用（最後の的と、描画の時間。「表示」の値と途中の的の頼みを入れる）
        const EditorIcons* m_icons = nullptr;         ///< 借用（上の帯の印の絵。8c-2c）
        AudioSystem* m_audioSystem = nullptr;         ///< 借用（音を消す印。8c-2c）
        GameViewState* m_state = nullptr;             ///< 借用（最大表示の状態。印と選びとショートカットが頼みを出す）
        int m_contentWidth = 0;                       ///< 前の Show の中身の幅（画素。見えないときは 0）
        int m_contentHeight = 0;                      ///< 前の Show の中身の高さ（画素。見えないときは 0）
        bool m_isImageVisible = false;                ///< 前の Show で絵を出したか
        Vector2 m_imageOrigin;                        ///< 最後に絵を出した所の左上（ImGui の座標）
        Vector2 m_imageSize;                          ///< 最後に出した絵の大きさ（画素）
        bool m_areDebugLinesVisible = true;           ///< Game の窓にデバッグの線を描くか（上の帯の Gizmos。8c-2）
        bool m_isFocusRequested = false;              ///< 次の Show で窓を前に出すか（RequestFocus。8c-2b）
        bool m_areStatsVisible = false;               ///< 絵の左上に Stats を重ねるか（上の帯の Stats。既定は出さない。8c-2c）
        std::function<std::string(DebugLanguage)> m_overlayTextSource; ///< 絵の左上に重ねる説明の文（SetOverlayTextSource。無ければ重ねない）
        bool m_isOverlayTextVisible = true;           ///< 説明の文を重ねるか（上の帯の「説明」。既定は出す。保存しない）
        int m_captureSizeIndex = 0;                   ///< 上の帯の「撮る大きさ」（0 は自由 = 窓の中身の大きさ。保存しない）
        Vector2 m_pointerScale{ 1.0f, 1.0f };         ///< 的の大きさ ÷ 見せている大きさ（縮めて見せている間だけ 1 でない）
        bool m_hasAppliedSavedSettings = false;       ///< imgui.ini に残した「再生のとき」の選びを、GameViewState に当てたか（HandleInput の最初の 1 回）
        bool m_wasMaximized = false;                  ///< 前の Show が最大表示だったか（最大表示に入ったフレームに、絵の窓を前に出す）
        RollingTimingStat m_frameSeconds;             ///< 直近のフレームの時間（倍率を掛けない Δ 時間。秒。Stats の FPS。8c-2c）
        int m_debugTargetIndex = -1;                  ///< 「表示」で窓いっぱいに出す途中の的（RenderSystem::GetDebugTargets の番号。-1 は出さない。保存しない）
        float m_targetExposure = 1.0f;                ///< 途中の的の、線形の色の表示の露出（「調整」）
        float m_targetDepthRange = 50.0f;             ///< 途中の的の、深度の表示の距離（m。「調整」）
        int m_targetCubeFace = 0;                     ///< 途中の的の、キューブの面（「調整」）
        int m_targetMipLevel = 0;                     ///< 途中の的の、ミップ（「調整」）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
