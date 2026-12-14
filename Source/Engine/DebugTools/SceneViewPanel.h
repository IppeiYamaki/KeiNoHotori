#pragma once

#if ENGINE_DEBUG_TOOLS

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Engine/DebugTools/SceneViewClick.h"
#include "Engine/Render/MaterialDebugView.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Scene/SceneViewCameraMotion.h"
#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/Vector2.h"

namespace Engine {
    class DebugImGuiSystem;
    class EditorIcons;
    class RenderSystem;
    struct SceneEditTools;

    /// @brief Debug の Scene の窓（「シーン###Scene」。8c-2）。編集用のカメラから見た場面（RenderSystem の編集用の的）を ImGui::Image で出し、窓の中身の大きさと絵の位置を覚える。
    ///        編集用のカメラ（姿勢と操作）を持ち、絵の上のマウスとキーで動かす。Application が持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。既定の配置では真ん中（Game の窓と同じ場所のタブ。DebugImGuiSystem::RegisterDefaultDock）。
    ///        編集用のカメラは、この窓が持つ姿勢（位置と回転）で、Scene の GameObject ではない（階層に出ず、Scene を切り替えても残る）。最初の姿勢は、カメラのある
    ///        最初のフレームのメインのビューから取る（カメラの無い間は、既定の姿勢）。画角・近い面・遠い面・消す色・ポストエフェクト・空は、メインのカメラと同じ
    ///        （メインのビューの写しに、編集用のカメラの view と位置と、縦横比だけ替えた projection を入れる。カメラの無い場面は、CameraComponent の既定の画角と面）。
    ///        絵は、編集用の的の表示用の SRV（A を 1 に固定）で、的の大きさで出す（窓の中身より大きい分は窓が切る。境目を動かしたフレームは、中身と的の大きさがずれ、
    ///        Application が次のフレームの頭で、覚えた中身の大きさに編集用の出力を合わせる。RenderSystem::ResizeEditorOutput。最初に見えたフレームは的がまだ無く、
    ///        次のフレームから絵が出る）。
    ///        絵を出したフレームだけ、Show が編集用の視点を返す（Application が RenderFrame::m_editorView に入れ、RenderSystem::Draw がそのフレームに描く。窓が見えない
    ///        フレーム（ほかのタブの裏、畳んだ、閉じた）は返さないので、編集用の視点は描かれない）。絵は、同じフレームの ImGuiPass が編集用の的を読む状態にしてから描く
    ///        （Show の後、そのフレームの Draw までの間に的を作り直さない）。
    ///        操作: 入力の段（HandleInput）で、ImGui の io からマウスとキーを読み、SceneViewCameraMotion（SceneViewCameraController と同じ操作の中身）で姿勢を動かす
    ///        （このフレームの絵から動く）。ドラッグを始めるのは、絵の上で押したボタン（DebugImGuiSystem::IsSceneViewHoldingMouse）だけで、離すまで続く（絵の外へ出ても
    ///        続く）。ホイールは、絵の上か、絵の上で押したボタンを持っている間だけ（ギズモが掴んでいる間を除く）。キー（W / S / A / D / Q / E、Shift、Alt）は、ImGui の入力欄を使っている間は読まない。
    ///        絵の上で押したボタンを持っている間、キーはゲームに渡さない（DebugImGuiSystem::IsCapturingKeyboard）。飛ぶ速さの時間は、倍率を掛けない経過時間
    ///        （Time::GetUnscaledDeltaTime。一時停止の間も飛べる）。ギズモがマウスを使っている間は、ドラッグを始めず、ホイールも読まない（Game の窓と同じく、掴んでいる間は
    ///        マウスがカメラに届かない）。画面の大きさは編集用の的の大きさ、画角と近い面はメインのビューの射影から読む（TryReadPerspectiveLens）。
    ///        帯（8c-2c。印は EditorIcons の絵）: 上の帯は、ギズモを置く所（物の原点か中心）、移動と回転の軸の向き（ワールドかローカル）、Ctrl の刻み（小さな窓）。
    ///        左の縦の帯は、道具（手 Q・移動 W・回転 E・拡大 R。手の間は、絵の上の左ドラッグで平行移動する）。下の帯は、カメラ（小さな窓に、移動の速さ、
    ///        見回しの感度（度）、ホイールの寄り、注視点の距離（Component のインスペクターと同じ範囲と刻み。SceneViewCameraFieldRanges）と
    ///        「ゲームのカメラへ合わせる」（今のメインのビューの位置と向きにする））、ポストエフェクト（外すと、ポストエフェクトと遮蔽（AO）を掛けない）、
    ///        デバッグの線（この窓だけ）、格子。道具と見える物の値は、Application が持つ SceneEditTools（SceneDebugPanel と共有）。値は保存しない。
    ///        絵は、帯を引いた残りの大きさに収めて出す（的が大きいフレームは、右と下を切る。帯に重ねない）。
    ///        選んだ物へ寄る: F と階層のダブルクリックは、SceneDebugPanel が、ゲームのカメラでなく、この窓の編集用のカメラを寄せる（FrameSphere。窓が隠れていても。8c-2b）。
    ///        窓は × で閉じられる（SetEnabled で出し直す。見本の GameMain は「デバッグ」の窓のチェックで切り替える）。出しているかは保存しない（起動のときは出す）。
    ///        クリックで選ぶ（レーン E）: 絵の上で左を押し、ほとんど動かさずに離したら（SceneViewClick）、押した画素を覚える（TakeClickedPixel で取る。選ぶのは
    ///        SceneDebugPanel）。候補にするのは、ギズモを掴んでいない、Alt と右・中を押していない、「手」の道具でないときだけ（Unity と同じ）。
    ///        毎フレーム、SceneDebugPanel::HandleGizmoInput の次に HandleInput を、GameViewPanel::Show の次に Show を、Application が呼ぶ。
    class SceneViewPanel final {
    public:
        /// @brief 窓の ID（題名の ### の後ろ。imgui.ini の窓の名前と、既定の配置で窓を置くときの名前）。
        static constexpr const char* kWindowId = "Scene";

        /// @brief 窓の題名（日本語は "シーン###Scene"、英語は "Scene"。ID はどちらも kWindowId）。
        /// @param isSceneDirty 今の場面に保存していない変更があるか（題名に * を付ける。ID は変わらない。エンジン化の E2 ⑤）
        [[nodiscard]] static const char* GetWindowTitle(DebugLanguage language, bool isSceneDirty = false);

        /// @brief 今の場面に保存していない変更があるか（題名に * を付ける。Application が毎フレーム渡す。エンジン化の E2 ⑤）。
        void SetSceneDirty(bool isDirty) { m_isSceneDirty = isDirty; }

        /// @brief Scene の窓の絵に引っ張って置いたプレハブ（パスと、見ている先の地面の位置。取ると下ろす。エンジン化の E2 ⑥）。
        struct DroppedPrefab final {
            std::string m_path;  ///< Assets からの相対パスの UTF-8
            Vector3 m_position;  ///< 置く位置（ワールド。見ている向きが地面（y = 0）と交わる所。交わらなければ 5 m 先）
        };
        [[nodiscard]] std::optional<DroppedPrefab> TakeDroppedPrefab() { return std::exchange(m_droppedPrefab, std::nullopt); }

        /// @param imGuiSystem  言語を読み、窓の既定の場所を登録し、絵の上にマウスがあるかを知らせ、押したボタンの持ち主を聞く（借用。自分より長く生きる）
        /// @param renderSystem 編集用の的を読む（借用。自分より長く生きる）
        /// @param tools        道具と見える物の値（帯で書き、手の道具と格子とデバッグの線を読む。借用。自分より長く生きる。8c-2c）
        /// @param icons        帯の印の絵（借用。自分より長く生きる。8c-2c）
        SceneViewPanel(DebugImGuiSystem& imGuiSystem, RenderSystem& renderSystem, SceneEditTools& tools, const EditorIcons& icons);
        SceneViewPanel(const SceneViewPanel&) = delete;
        SceneViewPanel& operator=(const SceneViewPanel&) = delete;

        /// @brief 編集用のカメラの操作（入力の段。毎フレーム 1 回、DebugImGuiSystem::NewFrame と SceneDebugPanel::HandleGizmoInput の後、ゲームの更新の前に呼ぶ）。
        /// @param shownView         前のフレームのメインのビュー（RenderFrame::m_mainView。描画の入力を集める前なので、前のフレームの値。画角と近い面を読む）
        /// @param isGizmoUsingMouse ギズモがマウスを使っているか（使っている間は、ドラッグを始めず、ホイールも読まない）
        /// @note  窓を閉じている間と、前の Show で絵を出さなかった間は、ドラッグを終えて何もしない。
        void HandleInput(const RenderView& shownView, bool isGizmoUsingMouse);

        /// @brief 窓を出し（上の帯と絵）、中身の大きさと絵の位置を覚え、絵の上にマウスがあるかを DebugImGuiSystem に知らせる。絵を出したフレームは、このフレームに描く
        ///        編集用の視点を返す。
        /// @param mainView このフレームのメインのビュー（World::CollectRender の後の RenderFrame::m_mainView）
        /// @return 絵を出したら、編集用の視点。出さなければ（窓を閉じている、見えない、編集用の的がまだ無い）std::nullopt
        [[nodiscard]] std::optional<RenderView> Show(const RenderView& mainView);

        /// @brief 編集用のカメラを、球が絵に収まる所へ寄せる（向きは変えない。注視点は球の中心。決め方は SceneViewCameraMotion::FrameSphere）。
        /// @note  レンズは、前の Show で読んだ物（絵の大きさと、メインのビューの画角と近い面）。次の Show の絵から動く。
        void FrameSphere(const SceneViewCameraSphere& sphere);

        /// @brief 編集用の視点にだけ描く線（格子。8c-2c）を lines に入れる（空にしてから。前の Show で絵を出さなかったフレームと、下の帯の「格子」を外している間は空）。
        ///        格子は、編集用のカメラの注視点（姿勢の前の向きへ、注視点までの距離だけ進んだ所）の近くを中心にする（BuildEditorGridLines）。
        /// @param lines 入れる先（Application が、毎フレーム Show の後に RenderFrame::m_editorLines を渡す）
        void BuildEditorLines(std::vector<DebugLine>& lines) const;

        /// @brief 窓を出すか（既定は出す。× で閉じると false になる）。
        void SetEnabled(bool isEnabled) { m_isEnabled = isEnabled; }
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

        /// @brief 前の Show で覚えた窓の中身の大きさ（画素。窓が見えないとき、閉じているとき、Show の前は 0）。
        [[nodiscard]] int GetContentWidth() const { return m_contentWidth; }
        [[nodiscard]] int GetContentHeight() const { return m_contentHeight; }

        /// @brief 前の Show で絵を出したか（窓が見えて、編集用の的があった）。
        [[nodiscard]] bool IsImageVisible() const { return m_isImageVisible; }

        /// @brief 前の Show で、窓（とその中の小さな窓）にフォーカスがあったか（再生の間の Q / W / E / R / X の効く条件。8c-2c）。
        [[nodiscard]] bool IsWindowFocused() const { return m_isWindowFocused; }

        /// @brief 編集用のカメラの注視点（カメラの前の、注視点の距離の所。ワールド。エディターで作った物を置く所。エンジン化の E3）。
        [[nodiscard]] Vector3 GetPivotPoint() const { return m_pose.m_position + m_pose.m_rotation.Rotate(Vector3::Forward()) * m_motion.GetPivotDistance(); }

        /// @brief 最後に絵を出した所の左上（ImGui の座標）と、絵の大きさ（編集用の的の大きさ。画素）。
        /// @note  絵を出さなかったフレームは、前に出した値のまま。Show の前は (0, 0)。
        [[nodiscard]] const Vector2& GetImageOrigin() const { return m_imageOrigin; }
        [[nodiscard]] const Vector2& GetImageSize() const { return m_imageSize; }

        /// @brief このフレームの入力の段で決まったクリックの画素（編集用の的の画素。左上が 0。レーン E）を取り出す（取ったら空になる）。
        /// @return クリックが無ければ std::nullopt
        [[nodiscard]] std::optional<Vector2> TakeClickedPixel();

        /// @brief 前の Show で絵を描いた編集用の視点（SceneDebugPanel がギズモの画面に使う。8c-2）。
        /// @return 絵を出さなかったフレームは nullptr（借用。次の Show まで有効）
        [[nodiscard]] const RenderView* FindShownView() const { return m_shownView ? &*m_shownView : nullptr; }

    private:
        bool m_isSceneDirty = false; ///< 保存していない変更があるか（SetSceneDirty）
        std::optional<DroppedPrefab> m_droppedPrefab; ///< 置いたプレハブ（TakeDroppedPrefab）
        /// @brief 上の帯（ギズモを置く所、軸の向き、刻みの小さな窓）を出す（8c-2c）。
        void ShowTopBar(DebugLanguage language);

        /// @brief 左の縦の帯（手・移動・回転・拡大）を出す（8c-2c）。
        void ShowToolColumn(DebugLanguage language);

        /// @brief 下の帯（カメラの小さな窓、ポストエフェクト、デバッグの線、格子）を出す（8c-2c）。
        void ShowViewBar(const RenderView& mainView, DebugLanguage language);

        /// @brief カメラの小さな窓の中身（操作の値の欄と「ゲームのカメラへ合わせる」。8c-2 の上の帯から移した）。
        void ShowCameraSettings(const RenderView& mainView, DebugLanguage language);

        /// @brief 編集用のカメラのレンズ（画角と近い面は view の射影から読み、読めなければ CameraComponent の既定の値。画面の大きさは、最後に出した絵の大きさ）。
        [[nodiscard]] SceneViewCameraLens MakeLens(const RenderView& view) const;

        /// @brief 編集用の視点を作る（メインのビューの写しに、編集用のカメラの view と位置と、width ÷ height の縦横比の projection を入れる。「ポストエフェクト」を
        ///        外していれば、ポストエフェクトと遮蔽（AO）を全部 off にする）。
        [[nodiscard]] RenderView MakeEditorView(const RenderView& mainView, int width, int height) const;

        DebugImGuiSystem* m_imGuiSystem = nullptr;    ///< 借用（言語、絵の上か、押したボタンの持ち主）
        RenderSystem* m_renderSystem = nullptr; ///< 借用（編集用の的と、描き方のパストレースの選び。PT0）
        SceneEditTools* m_tools = nullptr;            ///< 借用（道具と見える物の値。8c-2c）
        const EditorIcons* m_icons = nullptr;         ///< 借用（帯の印の絵。8c-2c）
        bool m_isWindowFocused = false;               ///< 前の Show で、窓にフォーカスがあったか（8c-2c）
        SceneViewCameraMotion m_motion;               ///< 編集用のカメラの操作（値とドラッグの型）
        SceneViewCameraPose m_pose;                   ///< 編集用のカメラの姿勢（ワールドの位置と回転）
        SceneViewCameraLens m_lens;                   ///< 前の Show で読んだレンズ（FrameSphere が使う）
        bool m_hasPoseFromCamera = false;             ///< 姿勢を、カメラのあるフレームのメインのビューから取ったか（取るまでは、既定の姿勢）
        bool m_isEnabled = true;                      ///< 窓を出すか
        bool m_isPostEffectEnabled = true;            ///< 編集用の視点に、ポストエフェクトと遮蔽（AO）を掛けるか（上の帯の「ポストエフェクト」）
        MaterialDebugView m_materialDebugView = MaterialDebugView::None; ///< 編集用の視点の、材質の値を色で見る表示（上の帯の「表示」。Game の窓とは別。保存しない）
        int m_contentWidth = 0;                       ///< 前の Show の中身の幅（画素。見えないときは 0）
        int m_contentHeight = 0;                      ///< 前の Show の中身の高さ（画素。見えないときは 0）
        bool m_isImageVisible = false;                ///< 前の Show で絵を出したか
        bool m_isImageHovered = false;                ///< 前の Show で、絵の上にマウスがあったか（上にほかの窓やポップアップが重なれば外れる）
        Vector2 m_imageOrigin;                        ///< 最後に絵を出した所の左上（ImGui の座標）
        Vector2 m_imageSize;                          ///< 最後に出した絵の大きさ（画素）
        std::optional<RenderView> m_shownView;        ///< 前の Show で絵を描いた編集用の視点（絵を出さなかったフレームは空）
        SceneViewClick m_click;                       ///< クリックとドラッグの見分け（レーン E）
        std::optional<Vector2> m_clickedPixel;        ///< このフレームに決まったクリックの画素（TakeClickedPixel で取る。レーン E）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
