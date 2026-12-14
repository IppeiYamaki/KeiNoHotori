#include "Engine/DebugTools/SceneViewPanel.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/DebugTools/EditorGrid.h"
#include "Engine/DebugTools/EditorIconWidgets.h"
#include "Engine/DebugTools/EditorIcons.h"
#include "Engine/DebugTools/SceneEditTools.h"
#include "Engine/DebugTools/ViewModeMenu.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Platform/Time.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Scene/Components/CameraComponent.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/DebugTools/EditorDragDrop.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        constexpr float kFirstWindowWidth = 640.0f;  ///< 窓が浮いて出るときの、最初の幅（画素。同じ場所の窓が浮いている配置に、後から足されたとき）
        constexpr float kFirstWindowHeight = 400.0f; ///< 同じく、最初の高さ
        constexpr float kDefaultCameraHeight = 1.5f; ///< カメラの無い間の、編集用のカメラの高さ（m）
        constexpr float kDefaultCameraBack = 6.0f;   ///< 同じく、原点から手前（−Z）へ離す距離（m。向きは +Z）
        constexpr float kToolbarFieldWidth = 56.0f;  ///< カメラの設定の数の欄の幅（画素）
        constexpr float kPopupFieldWidth = 80.0f;    ///< 刻みの小さな窓の数の欄の幅（画素。8c-2c）

        /// @brief 上の帯の部品を左から並べる道具（窓の幅に収まらない部品は、次の行に回す。窓が切って見えなくなるため。狭い窓では帯が 2 行以上になる）。
        class ToolbarLayout final {
        public:
            /// @brief 次の部品を置く場所を決める（2 つ目からは前の部品の右。残りの幅が width より狭ければ、次の行の頭）。
            /// @param width 次の部品の幅（画素。ラベルを含む）
            void PlaceNext(float width) {
                if (!m_isFirstItem) {
                    ImGui::SameLine();
                    if (ImGui::GetContentRegionAvail().x < width) {
                        ImGui::NewLine();
                    }
                }
                m_isFirstItem = false;
            }

        private:
            bool m_isFirstItem = true;
        };

        /// @brief ラベルの見える部分の幅（### の後ろは数えない）。
        [[nodiscard]] float CalcLabelWidth(const char* label) { return ImGui::CalcTextSize(label, nullptr, true).x; }

        /// @brief 上の帯の数の欄 1 つ（幅をそろえ、マウスを乗せたときに長い説明を出す）。
        /// @return 変えた値（範囲に収めた有限の値）。変えなかったか、有限でなければ std::nullopt
        std::optional<float> EditToolbarFloat(ToolbarLayout& layout, const char* label, const char* tooltip, float value, float speed, float minValue, float maxValue, const char* format) {
            layout.PlaceNext(kToolbarFieldWidth + ImGui::GetStyle().ItemInnerSpacing.x + CalcLabelWidth(label));
            ImGui::SetNextItemWidth(kToolbarFieldWidth);
            const bool isChanged = ImGui::DragFloat(label, &value, speed, minValue, maxValue, format, ImGuiSliderFlags_AlwaysClamp);
            ImGui::SetItemTooltip("%s", tooltip);
            return isChanged && std::isfinite(value) ? std::optional<float>(std::clamp(value, minValue, maxValue)) : std::nullopt;
        }
    } // namespace

    namespace {
        /// @brief 視点の見ている向きが地面（y = 0）と交わる所（交わらないか、遠すぎれば 5 m 先。エンジン化の E2 ⑥）。
        [[nodiscard]] Vector3 FindDropPosition(const RenderView& view) {
            constexpr float kFallbackDistance = 5.0f;
            constexpr float kMaxDistance = 100.0f;
            // view は世界からカメラへの行列（行ベクトルに右から掛ける）。カメラの前の向きは、view の 3 列目
            Vector3 forward(view.m_view.Get(0, 2), view.m_view.Get(1, 2), view.m_view.Get(2, 2));
            const float length = std::sqrt(forward.x * forward.x + forward.y * forward.y + forward.z * forward.z);
            if (length > 0.0f) {
                forward = Vector3(forward.x / length, forward.y / length, forward.z / length);
            }
            if (forward.y < -0.01f) {
                const float distance = -view.m_position.y / forward.y;
                if (distance > 0.0f && distance < kMaxDistance) {
                    return Vector3(view.m_position.x + forward.x * distance, 0.0f, view.m_position.z + forward.z * distance);
                }
            }
            return Vector3(view.m_position.x + forward.x * kFallbackDistance, view.m_position.y + forward.y * kFallbackDistance, view.m_position.z + forward.z * kFallbackDistance);
        }
    } // namespace

    const char* SceneViewPanel::GetWindowTitle(DebugLanguage language, bool isSceneDirty) {
        if (isSceneDirty) {
            return SelectDebugText(language, "シーン *###Scene", "Scene *###Scene");
        }
        return SelectDebugText(language, "シーン###Scene", "Scene");
    }

    SceneViewPanel::SceneViewPanel(DebugImGuiSystem& imGuiSystem, RenderSystem& renderSystem, SceneEditTools& tools, const EditorIcons& icons)
        : m_imGuiSystem(&imGuiSystem)
        , m_renderSystem(&renderSystem)
        , m_tools(&tools)
        , m_icons(&icons) {
        // カメラの無い間の姿勢（原点の手前の少し上から、+Z を向く）
        m_pose.m_position = Vector3(0.0f, kDefaultCameraHeight, -kDefaultCameraBack);
        // 既定の配置では真ん中（Game の窓と同じ場所のタブ。Game の窓の後に登録する）。4 列の配置では左の列の下（9l）
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::SceneView);
    }

    void SceneViewPanel::HandleInput(const RenderView& shownView, bool isGizmoUsingMouse) {
        // 前のフレームのクリックは、取られなくても捨てる（選ぶのは、決まったフレームの SceneDebugPanel::Show だけ）
        m_clickedPixel.reset();
        // 窓を閉じている間と、絵を出さなかった（見えない）間は、ドラッグとクリックの候補を終えて何もしない
        if (!m_isEnabled || !m_isImageVisible) {
            m_motion.CancelDrag();
            m_click.Cancel();
            return;
        }
        const ImGuiIO& io = ImGui::GetIO();
        // ドラッグを始めるのは、絵の上で押したボタン（DebugImGuiSystem が、押したフレームに、前のフレームの「絵の上か」で持ち主を決める）だけ。ギズモが
        // マウスを使っている間は始めない。押しているかは、どこでも渡す（絵の外へ出ても、離すまで続く）
        const bool isHoldingMouse = m_imGuiSystem->IsSceneViewHoldingMouse();
        const bool canStartDrag = isHoldingMouse && !isGizmoUsingMouse;
        const auto readButton = [&io, canStartDrag](ImGuiMouseButton button) { return SceneViewCameraButton{ canStartDrag && io.MouseClicked[button], io.MouseDown[button] }; };
        SceneViewCameraInput input;
        input.m_left = readButton(ImGuiMouseButton_Left);
        input.m_right = readButton(ImGuiMouseButton_Right);
        input.m_middle = readButton(ImGuiMouseButton_Middle);
        // キーは ImGui の io から読む（絵の上で押したボタンを持っている間、Input はゲームにキーを渡さない）。入力欄を使っている間は読まない
        if (!io.WantTextInput) {
            input.m_isAltDown = io.KeyAlt;
            input.m_isShiftDown = io.KeyShift;
            input.m_isWDown = ImGui::IsKeyDown(ImGuiKey_W);
            input.m_isSDown = ImGui::IsKeyDown(ImGuiKey_S);
            input.m_isADown = ImGui::IsKeyDown(ImGuiKey_A);
            input.m_isDDown = ImGui::IsKeyDown(ImGuiKey_D);
            input.m_isQDown = ImGui::IsKeyDown(ImGuiKey_Q);
            input.m_isEDown = ImGui::IsKeyDown(ImGuiKey_E);
        }
        input.m_mouseDelta = Vector2(io.MouseDelta.x, io.MouseDelta.y);
        // 「手」の道具の間は、Alt の無い左ドラッグを平行移動にする（8c-2c。ギズモは出ないので、左を取り合わない）
        input.m_isLeftPan = m_tools->m_tool == SceneEditTool::Hand;
        // ホイールは、絵の上か、絵の上で押したボタンを持っている間だけ（右ボタン + ホイールで速さを変える。ほかの窓の上のホイールは、その窓のスクロール）。
        // ギズモがマウスを使っている間は読まない（Game の窓と同じく、掴んでいる間はマウスがカメラに届かない。寄ると、掴んだ所がカーソルの下から離れる）
        if (!isGizmoUsingMouse && (m_isImageHovered || isHoldingMouse)) {
            input.m_mouseWheel = io.MouseWheel;
        }
        // 飛ぶ速さは、倍率を掛けない経過時間（一時停止の間も、止めた場面を別の向きから見られる）。姿勢を書いたかは見ない（このフレームの Show が、今の姿勢で視点を作る）
        static_cast<void>(m_motion.Update(input, MakeLens(shownView), Time::GetUnscaledDeltaTime(), m_pose));

        // クリックで選ぶ（レーン E）: 絵の上で押した左（前のフレームの「絵の上か」で決まる持ち主）を、ギズモを掴まず、Alt（回り込み）と右・中（見回しと平行移動）を押さず、
        // 「手」の道具（左ドラッグが平行移動）でないときだけ候補にし、ほとんど動かさずに離したら決める
        const bool isOtherButtonDown = io.MouseDown[ImGuiMouseButton_Right] || io.MouseDown[ImGuiMouseButton_Middle];
        SceneViewClickInput clickInput;
        clickInput.m_isPressed = io.MouseClicked[ImGuiMouseButton_Left];
        clickInput.m_isReleased = io.MouseReleased[ImGuiMouseButton_Left];
        clickInput.m_mousePosition = Vector2(io.MousePos.x, io.MousePos.y);
        clickInput.m_canStart = isHoldingMouse && m_isImageHovered && !isGizmoUsingMouse && !io.KeyAlt && !isOtherButtonDown && m_tools->m_tool != SceneEditTool::Hand;
        clickInput.m_shouldCancel = isGizmoUsingMouse || isOtherButtonDown;
        if (const std::optional<Vector2> clicked = m_click.Update(clickInput)) {
            // 押した位置を、絵の左上からの画素にする（絵は的の左上を合わせて出すので、的の画素と同じ。絵の外は捨てる）
            const Vector2 pixel = *clicked - m_imageOrigin;
            if (pixel.x >= 0.0f && pixel.y >= 0.0f && pixel.x < m_imageSize.x && pixel.y < m_imageSize.y) {
                m_clickedPixel = Vector2(std::floor(pixel.x), std::floor(pixel.y));
            }
        }
    }

    std::optional<Vector2> SceneViewPanel::TakeClickedPixel() {
        std::optional<Vector2> pixel = m_clickedPixel;
        m_clickedPixel.reset();
        return pixel;
    }

    std::optional<RenderView> SceneViewPanel::Show(const RenderView& mainView) {
        m_contentWidth = 0;
        m_contentHeight = 0;
        m_isImageVisible = false;
        m_isImageHovered = false;
        m_isWindowFocused = false;
        // 最初の姿勢は、カメラのある最初のフレームのメインのビューから取る（窓を閉じていても取る。出したときに、ゲームのカメラの場所から始まるように）。
        // view が壊れていて取れなくても、試すのは 1 回だけ
        if (!m_hasPoseFromCamera && mainView.m_hasCamera) {
            if (const std::optional<SceneViewCameraPose> pose = TryMakeSceneViewCameraPose(mainView.m_view)) {
                m_pose = *pose;
            }
            m_hasPoseFromCamera = true;
        }
        std::optional<RenderView> editorView;
        if (m_isEnabled) {
            const DebugLanguage language = m_imGuiSystem->GetLanguage();
            // 浮いて出るときの最初の大きさ（絵の大きさを窓の中身の大きさに合わせるので、中身から窓の大きさを決められない。ドックの中では使われない）
            ImGui::SetNextWindowSize(ImVec2(kFirstWindowWidth, kFirstWindowHeight), ImGuiCond_FirstUseEver);
            // 絵を窓の端まで出す（余白を 0 にし、はみ出した分でスクロールさせない。Game の窓と同じ）。ID は ### の後ろの英語（FW12-DBG-002）。× で閉じられる
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            const bool isVisible = ImGui::Begin(GetWindowTitle(language, m_isSceneDirty), &m_isEnabled, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            ImGui::PopStyleVar();
            if (isVisible) {
                // 窓にフォーカスがあるか（再生の間の Q / W / E / R / X は、Scene の窓が前のときだけ効く。SceneDebugPanel が同じフレームに読む。8c-2c）
                m_isWindowFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
                // 上の帯（ギズモを置く所、軸の向き、刻み。8c-2c）
                ShowTopBar(language);
                // 絵の大きさ（編集用の出力の大きさ）は、残りから左の縦の帯の幅と下の帯の高さを引いた物（帯は絵に重ねない。絵の上の取り合いを崩さないため）
                const ImGuiStyle& style = ImGui::GetStyle();
                const ImVec2 available = ImGui::GetContentRegionAvail();
                const float imageAreaHeight = std::max(0.0f, available.y - (GetEditorIconButtonHeight() + style.ItemSpacing.y));
                const float rowTop = ImGui::GetCursorPosY();
                // 左の縦の帯（手・移動・回転・拡大）と、その右の絵。絵の幅は、帯を置いた後の残り（印が読めずに文字のボタンになった帯も、本当の幅で引く）
                ShowToolColumn(language);
                ImGui::SameLine();
                const float imageAreaWidth = std::max(0.0f, ImGui::GetContentRegionAvail().x);
                m_contentWidth = static_cast<int>(imageAreaWidth);
                m_contentHeight = static_cast<int>(imageAreaHeight);
                // 窓の大きさのうち絵の場所でない分（タブの行、上と下の帯、左の道具の列）を知らせる（4 列の配置で、絵の場所を 16:9 にする幅を求めるのに使う。9l）
                const ImVec2 windowSize = ImGui::GetWindowSize();
                m_imGuiSystem->SetViewChrome(DebugDockArea::SceneView, DebugViewChrome{ windowSize.x - imageAreaWidth, windowSize.y - imageAreaHeight });
                if (const RenderTarget* const target = m_renderSystem->FindEditorTarget()) {
                    // 的の大きさで描く（中身の大きさに合わせるのは次のフレームの頭）。中身より大きい分は、帯に重ならないように切って出す（左上を合わせるので、
                    // 見えている画素の位置は的と同じ）
                    const RenderTargetDesc& desc = target->GetDesc();
                    const ImVec2 targetSize(static_cast<float>(desc.m_width), static_cast<float>(desc.m_height));
                    const ImVec2 shownSize(std::min(targetSize.x, imageAreaWidth), std::min(targetSize.y, imageAreaHeight));
                    if (shownSize.x >= 1.0f && shownSize.y >= 1.0f) {
                        ImGui::Image(ImTextureRef(static_cast<ImTextureID>(target->GetDisplaySrvGpuPointer())), shownSize, ImVec2(0.0f, 0.0f),
                            ImVec2(shownSize.x / targetSize.x, shownSize.y / targetSize.y));
                        // 絵の左上と大きさ（ギズモの画面。大きさは的の大きさ）と、絵の上にマウスがあるか（上にほかの窓やポップアップが重なれば外れる。
                        // 次のフレームのマウスとキーの行き先）
                        const ImVec2 imageMin = ImGui::GetItemRectMin();
                        m_imageOrigin = Vector2(imageMin.x, imageMin.y);
                        m_imageSize = Vector2(targetSize.x, targetSize.y);
                        m_isImageVisible = true;
                        m_isImageHovered = ImGui::IsItemHovered();
                        // プレハブを引っ張って置くと、見ている向きが地面（y = 0）と交わる所に置く（エンジン化の E2 ⑥）
                        if (ImGui::BeginDragDropTarget()) {
                            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kEditorPrefabPayload)) {
                                m_droppedPrefab = DroppedPrefab{ std::string(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize)),
                                    FindDropPosition(m_shownView ? *m_shownView : mainView) };
                            }
                            ImGui::EndDragDropTarget();
                        }
                        m_lens = MakeLens(mainView);
                        // 絵を出したフレームだけ、編集用の視点を描く（このフレームの Draw が、今出した的に描く）
                        editorView = MakeEditorView(mainView, static_cast<int>(desc.m_width), static_cast<int>(desc.m_height));
                    }
                }
                else if (m_renderSystem->GetEditorOutputWidth() > 0) {
                    // 作るか作り直すのに失敗した（Warn は RenderSystem が出してある）。まだ作っていないだけのフレーム（最初に見えたフレーム。Application が、
                    // 次のフレームの頭に中身の大きさで作る）は、何も出さない
                    ImGui::TextDisabled("%s", SelectDebugText(language, "編集用の的がありません（ログの Warn を見てください）", "No editor target (see the Warn in the log)"));
                }
                // 下の帯は、絵の場所の下の端に置く（絵がまだ小さいフレームも、帯が跳ばないように）
                ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), rowTop + imageAreaHeight + style.ItemSpacing.y));
                ShowViewBar(mainView, language);
            }
            ImGui::End();
        }
        // 次のフレームのマウスとキーの行き先に使う（絵の上で押したボタンは、全部離すまで編集用のカメラの物）
        m_imGuiSystem->SetSceneViewHovered(m_isImageHovered);
        // ギズモの画面に使う（次の Show まで、この視点で描いた絵が出ている）
        m_shownView = editorView;
        return editorView;
    }

    void SceneViewPanel::FrameSphere(const SceneViewCameraSphere& sphere) {
        // 向きは変えない（位置と注視点の距離だけ。球の確かめと距離の決め方は SceneViewCameraMotion::FrameSphere）
        static_cast<void>(m_motion.FrameSphere(sphere.m_center, sphere.m_radius, m_lens, m_pose));
    }

    void SceneViewPanel::BuildEditorLines(std::vector<DebugLine>& lines) const {
        lines.clear();
        if (!m_isImageVisible || !m_tools->m_isGridVisible) {
            return;
        }
        // 格子は、注視点（SceneViewCameraMotion が回り込みと寄りの中心にする点）の近くを中心にする
        const Vector3 focus = m_pose.m_position + m_pose.m_rotation.Rotate(Vector3::Forward()) * m_motion.GetPivotDistance();
        BuildEditorGridLines(focus, lines);
    }

    void SceneViewPanel::ShowTopBar(DebugLanguage language) {
        SceneEditTools& tools = *m_tools;
        // 表示（Unity の Draw Mode に当たる。材質の値と光と色分けの表示。途中の的は Game の窓だけ。保存しない）
        // パストレース（PT0）は RenderSystem の値（1 度に 1 つの窓だけ。Game の窓で選ぶと、こちらは通常に戻る）。選んでいる間は、材質の表示を通常として出す
        const bool isPathTraced = m_renderSystem->GetPathTracedView() == RenderViewId::Editor;
        if (const std::optional<ViewModeSelection> chosen = ShowViewModeMenu("SceneViewMode",
                ViewModeSelection{ isPathTraced ? MaterialDebugView::None : m_materialDebugView, -1, isPathTraced }, m_renderSystem->GetDebugColorKeys(), {},
                m_renderSystem->IsPathTraceAvailable(), language)) {
            m_materialDebugView = chosen->m_materialView;
            if (chosen->m_isPathTraced) {
                m_renderSystem->SetPathTracedView(RenderViewId::Editor);
            }
            else if (isPathTraced) {
                m_renderSystem->SetPathTracedView(std::nullopt);
            }
        }
        if (m_renderSystem->GetPathTracedView() == RenderViewId::Editor && m_renderSystem->GetPathTracePass() != nullptr) {
            ShowPathTraceStatus(*m_renderSystem->GetPathTracePass(), language);
        }
        ImGui::SameLine();
        // ギズモを置く所（押すと、物の原点と物の中心を行き来する）
        const bool isCenter = tools.m_pivotMode == GizmoPivotMode::Center;
        if (EditorIconButton(*m_icons, "PivotMode", isCenter ? EditorIcon::PivotCenter : EditorIcon::PivotPivot,
                isCenter ? SelectDebugText(language, "中心", "Center") : SelectDebugText(language, "原点", "Pivot"),
                isCenter ? SelectDebugText(language, "ギズモを物の中心（形の箱の中心）に置く。押すと原点に置く", "Gizmo at the center of the object's meshes (click for the pivot)")
                         : SelectDebugText(language, "ギズモを物の原点に置く。押すと中心（形の箱の中心）に置く", "Gizmo at the object's pivot (click for the center)"))) {
            tools.m_pivotMode = isCenter ? GizmoPivotMode::Pivot : GizmoPivotMode::Center;
        }
        ImGui::SameLine();
        // 移動と回転の軸の向き（X でも替わる。拡大はいつもローカルの軸なので押せない）
        const bool isScaleTool = tools.m_tool == SceneEditTool::Scale;
        const bool isLocal = isScaleTool || tools.m_space == GizmoSpace::Local;
        if (EditorIconButton(*m_icons, "Space", isLocal ? EditorIcon::SpaceLocal : EditorIcon::SpaceWorld,
                isLocal ? SelectDebugText(language, "ローカル", "Local") : SelectDebugText(language, "ワールド", "World"),
                isScaleTool ? SelectDebugText(language, "拡大はいつもローカルの軸", "Scale always uses the local axes")
                            : (isLocal ? SelectDebugText(language, "移動と回転の軸を物の向きにする（X）。押すとワールドの軸", "Move and rotate along the object's axes (X). Click for world axes")
                                       : SelectDebugText(language, "移動と回転の軸をワールドの軸にする（X）。押すと物の向き", "Move and rotate along the world axes (X). Click for local axes")),
                EditorIconButtonOptions{ false, !isScaleTool })) {
            tools.m_space = tools.m_space == GizmoSpace::World ? GizmoSpace::Local : GizmoSpace::World;
        }
        ImGui::SameLine();
        // Ctrl の刻み（押すと小さな窓で直す。範囲の外は範囲に収める。保存しない）
        if (EditorIconButton(*m_icons, "Snap", EditorIcon::Snap, SelectDebugText(language, "刻み", "Snap"),
                SelectDebugText(language, "Ctrl を押しながら動かすときの刻み（移動・回転・拡大）を直す", "Edit the snap values used while holding Ctrl (move, rotate, scale)"))) {
            ImGui::OpenPopup("SnapValues");
        }
        if (ImGui::BeginPopup("SnapValues")) {
            GizmoSnapValues snap = tools.m_snap;
            bool isChanged = false;
            ImGui::SetNextItemWidth(kPopupFieldWidth);
            isChanged |= ImGui::DragFloat(SelectDebugText(language, "移動 (m)###Move snap (m)", "Move snap (m)"), &snap.m_moveMeters, 0.01f, GizmoSnapValues::kMinMoveMeters,
                GizmoSnapValues::kMaxMoveMeters, "%.3f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SetNextItemWidth(kPopupFieldWidth);
            isChanged |= ImGui::DragFloat(SelectDebugText(language, "回転 (度)###Rotate snap (deg)", "Rotate snap (deg)"), &snap.m_rotateDegrees, 0.5f, GizmoSnapValues::kMinRotateDegrees,
                GizmoSnapValues::kMaxRotateDegrees, "%.1f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SetNextItemWidth(kPopupFieldWidth);
            isChanged |= ImGui::DragFloat(SelectDebugText(language, "拡大の倍率###Scale snap", "Scale snap"), &snap.m_scaleFactor, 0.01f, GizmoSnapValues::kMinScaleFactor,
                GizmoSnapValues::kMaxScaleFactor, "%.3f", ImGuiSliderFlags_AlwaysClamp);
            if (isChanged) {
                // 有限かと範囲は、ギズモに写すときに TransformGizmo::SetSnapValues が収める（SceneDebugPanel が毎フレーム写して、収めた値を戻す）
                tools.m_snap = snap;
            }
            ImGui::EndPopup();
        }
    }

    void SceneViewPanel::ShowToolColumn(DebugLanguage language) {
        struct ToolButton {
            SceneEditTool m_tool;
            EditorIcon m_icon;
            const char* m_id;
            const char* m_japanese;
            const char* m_english;
            const char* m_japaneseTooltip;
            const char* m_englishTooltip;
        };
        static constexpr std::array<ToolButton, 4> kTools = { {
            { SceneEditTool::Hand, EditorIcon::Hand, "HandTool", "手", "Hand", "手（Q）: 絵の上の左ドラッグで平行移動する。ギズモは出さない", "Hand (Q): pan with left drag; no gizmo" },
            { SceneEditTool::Move, EditorIcon::Move, "MoveTool", "移動", "Move", "移動（W）", "Move (W)" },
            { SceneEditTool::Rotate, EditorIcon::Rotate, "RotateTool", "回転", "Rotate", "回転（E）", "Rotate (E)" },
            { SceneEditTool::Scale, EditorIcon::Scale, "ScaleTool", "拡大", "Scale", "拡大（R）", "Scale (R)" },
        } };
        ImGui::BeginGroup();
        for (const ToolButton& button : kTools) {
            if (EditorIconButton(*m_icons, button.m_id, button.m_icon, SelectDebugText(language, button.m_japanese, button.m_english),
                    SelectDebugText(language, button.m_japaneseTooltip, button.m_englishTooltip), EditorIconButtonOptions{ m_tools->m_tool == button.m_tool, true })) {
                m_tools->m_tool = button.m_tool;
            }
        }
        ImGui::EndGroup();
    }

    void SceneViewPanel::ShowViewBar(const RenderView& mainView, DebugLanguage language) {
        SceneEditTools& tools = *m_tools;
        // 編集用のカメラの設定（押すと小さな窓に、移動の速さ、見回しの感度、ホイールの寄り、注視点の距離と「ゲームのカメラへ合わせる」。8c-2 の上の帯から移した）
        if (EditorIconButton(*m_icons, "CameraSettings", EditorIcon::Camera, SelectDebugText(language, "カメラ", "Camera"),
                SelectDebugText(language, "編集用のカメラの設定（速さ、感度、寄り、注視点、ゲームのカメラへ合わせる）", "Editor camera settings (speed, look, zoom, pivot, align to game camera)"))) {
            ImGui::OpenPopup("CameraSettings");
        }
        if (ImGui::BeginPopup("CameraSettings")) {
            ShowCameraSettings(mainView, language);
            ImGui::EndPopup();
        }
        // 見える物の切り替え（選んでいる印が出している物）
        const auto toggle = [this](const char* id, EditorIcon icon, const char* label, const char* tooltip, bool& value) {
            ImGui::SameLine();
            if (EditorIconButton(*m_icons, id, icon, label, tooltip, EditorIconButtonOptions{ value, true })) {
                value = !value;
            }
        };
        toggle("PostEffects", EditorIcon::PostEffect, SelectDebugText(language, "効果", "Effects"),
            SelectDebugText(language, "ゲームのカメラのポストエフェクト（ブルーム、トーンマップなど）と遮蔽（AO）を、この窓にも掛ける", "Apply the game camera's post effects (bloom, tone mapping, etc.) and ambient occlusion to this window too"),
            m_isPostEffectEnabled);
        toggle("SceneDebugLines", EditorIcon::DebugLines, SelectDebugText(language, "線", "Lines"),
            SelectDebugText(language, "この窓にデバッグの線（当たりの形、選んだ物の軸など）を出す（Game の窓の「Gizmos」とは別）", "Show debug lines in this window (separate from the Game window)"),
            tools.m_areDebugLinesVisible);
        toggle("Grid", EditorIcon::Grid, SelectDebugText(language, "格子", "Grid"),
            SelectDebugText(language, "この窓に、y = 0 の面の格子を出す（不透明の物に隠れる）", "Show the grid on the y = 0 plane in this window (hidden by opaque objects)"), tools.m_isGridVisible);
    }

    void SceneViewPanel::ShowCameraSettings(const RenderView& mainView, DebugLanguage language) {
        using Fields = SceneViewCameraFieldRanges;
        ToolbarLayout layout;
        // 欄は、Component（SceneViewCameraController）のインスペクターの欄と同じ範囲と刻み（範囲の外は打っても収める）。名前は短くし、マウスを乗せたときに説明を出す
        if (const std::optional<float> moveSpeed =
                EditToolbarFloat(layout, SelectDebugText(language, "速さ###Speed", "Speed"), SelectDebugText(language, "移動の速さ（m/s。右ボタン + W / S / A / D / Q / E で進む速さ）", "Move speed (m/s, RMB + W/S/A/D/Q/E)"),
                    m_motion.GetMoveSpeed(), Fields::kMoveSpeedDragSpeed, SceneViewCameraMotion::kMinMoveSpeed, SceneViewCameraMotion::kMaxMoveSpeed, "%.2f")) {
            m_motion.SetMoveSpeed(*moveSpeed);
        }
        // 見回しの感度は、1 ピクセルあたりの度で出す
        if (const std::optional<float> lookSensitivity = EditToolbarFloat(layout, SelectDebugText(language, "感度###Look", "Look"),
                SelectDebugText(language, "見回しの感度（1 ピクセルあたりの度。右ドラッグと Alt + 左ドラッグ）", "Look sensitivity (degrees per pixel, RMB drag and Alt + LMB drag)"), Math::ToDegrees(m_motion.GetLookSensitivity()),
                Fields::kLookSensitivityDragSpeedDegrees, Fields::kMinLookSensitivityDegrees, Fields::kMaxLookSensitivityDegrees, "%.3f")) {
            m_motion.SetLookSensitivity(Math::ToRadians(*lookSensitivity));
        }
        if (const std::optional<float> zoomStep = EditToolbarFloat(layout, SelectDebugText(language, "寄り###Zoom", "Zoom"),
                SelectDebugText(language, "ホイールの寄り（1 ノッチで注視点の距離を縮める割合）", "Zoom step (pivot distance ratio per wheel notch)"), m_motion.GetZoomStep(), Fields::kZoomStepDragSpeed,
                Fields::kMinZoomStep, Fields::kMaxZoomStep, "%.2f")) {
            m_motion.SetZoomStep(*zoomStep);
        }
        if (const std::optional<float> pivotDistance = EditToolbarFloat(layout, SelectDebugText(language, "注視点###Pivot", "Pivot"),
                SelectDebugText(language, "注視点の距離（m。回り込みとホイールの寄りの中心までの距離。カメラは動かさない）", "Pivot distance (m, the center of orbit and wheel zoom; the camera does not move)"),
                m_motion.GetPivotDistance(), Fields::kPivotDistanceDragSpeed, SceneViewCameraMotion::kMinPivotDistance, Fields::kMaxPivotDistance, "%.2f")) {
            m_motion.SetPivotDistance(*pivotDistance);
        }
        // ゲームのカメラへ合わせる（今のメインのビューの位置と向きにする。注視点の距離は変えない。カメラの無い場面では押せない）
        const ImGuiStyle& style = ImGui::GetStyle();
        const char* const alignLabel = SelectDebugText(language, "ゲームのカメラへ合わせる###Align to game camera", "Align to game camera");
        layout.PlaceNext(CalcLabelWidth(alignLabel) + style.FramePadding.x * 2.0f);
        ImGui::BeginDisabled(!mainView.m_hasCamera);
        if (ImGui::Button(alignLabel)) {
            if (const std::optional<SceneViewCameraPose> pose = TryMakeSceneViewCameraPose(mainView.m_view)) {
                m_pose = *pose;
                m_motion.CancelDrag();
            }
        }
        ImGui::EndDisabled();
    }

    SceneViewCameraLens SceneViewPanel::MakeLens(const RenderView& view) const {
        // 画角と近い面は、メインのビューの射影から読む。カメラの無い場面と、読めないときは、CameraComponent の既定の値
        SceneViewCameraLens lens;
        lens.m_fieldOfView = Math::ToRadians(CameraComponent::kDefaultFieldOfViewDegrees);
        lens.m_nearZ = CameraComponent::kDefaultNearZ;
        if (view.m_hasCamera) {
            static_cast<void>(TryReadPerspectiveLens(view.m_projection, lens));
        }
        // 画面の大きさは、最後に出した絵（編集用の的）の大きさ
        lens.m_viewportWidth = static_cast<int>(m_imageSize.x);
        lens.m_viewportHeight = static_cast<int>(m_imageSize.y);
        return lens;
    }

    RenderView SceneViewPanel::MakeEditorView(const RenderView& mainView, int width, int height) const {
        // 消す色、ポストエフェクト、空は、メインのカメラと同じ（写し）。view と位置は、編集用のカメラの姿勢から作る
        RenderView view = mainView;
        view.m_view = MakeSceneViewCameraView(m_pose);
        view.m_position = m_pose.m_position;
        // 射影は、メインのカメラの画角・近い面・遠い面のまま、縦横比だけを編集用の的の物に替える。カメラの無い場面は、CameraComponent の既定の値で作る
        const float aspect = height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
        view.m_projection = mainView.m_hasCamera
            ? ChangeProjectionAspect(mainView.m_projection, aspect)
            : Matrix::Perspective(Math::ToRadians(CameraComponent::kDefaultFieldOfViewDegrees), aspect, CameraComponent::kDefaultNearZ, CameraComponent::kDefaultFarZ);
        // 上の帯の「ポストエフェクト」を外していれば、ポストエフェクトと遮蔽（AO）を掛けない
        if (!m_isPostEffectEnabled) {
            view.m_postEffects = PostEffectSettings{};
        }
        // 上の帯の「表示」（Game の窓とは別の値。値を出す表示なら、RenderSystem::Draw がポストエフェクトと AO を外す）
        view.m_materialDebugView = m_materialDebugView;
        return view;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
