#include "Engine/Scene/Components/SceneViewCameraController.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>

#include "Engine/Graphics/Mesh.h"
#include "Engine/Platform/Input.h"
#include "Engine/Scene/ComponentTypeId.h"
#include "Engine/Scene/Components/CameraComponent.h"
#include "Engine/Scene/Components/Collider.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/ViewportInfo.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/GameObjectBounds.h"
#include "Engine/Scene/Physics/CollisionShape.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace Engine {
    namespace {
        /// @brief 物の大きさが分からない（Mesh も Collider も無い）ときに、ワールドの大きさの最大に掛けて半径にする値。
        constexpr float kScaleToFrameRadius = 0.5f;

        /// @brief インスペクターの欄の範囲と速さ（Debug の Scene の窓の上の帯と同じ値。8c-2）。
        using Fields = SceneViewCameraFieldRanges;

        /// @brief target を囲む球（SceneViewCameraController::TryComputeFrameSphere の説明の 1〜3 の順で探す）。
        /// @return 球（使う Transform の値が有限でなければ、中心か半径が有限でない値になる。TryComputeFrameSphere が Warn を出す）
        [[nodiscard]] SceneViewCameraSphere ComputeFrameSphere(const GameObject& target) {
            constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
            // Mesh の境界の箱は Scene/GameObjectBounds（8c-2c で、Debug のギズモの中心と共有するために外へ出した）
            MeshWorldBounds bounds;
            if (TryAddMeshWorldBounds(target, bounds)) {
                // 箱を囲む球（中心は箱の中心、半径は対角線の長さの半分）。有限でない隅があれば、残りの隅だけで寄らない
                const float radius = bounds.m_isFinite ? (bounds.m_max - bounds.m_min).Length() * 0.5f : kNaN;
                return SceneViewCameraSphere{ (bounds.m_min + bounds.m_max) * 0.5f, radius };
            }
            // Collider の道は、ワールド行列に有限でない値があれば、BuildWorldShape の中心（行列の全部の行を使って写した点）が有限でなくなる
            if (const Collider* collider = target.FindComponent<Collider>()) {
                const CollisionShape sphere = GetBoundingSphere(collider->BuildWorldShape());
                return SceneViewCameraSphere{ sphere.m_center, sphere.m_radius };
            }
            const Transform& transform = target.GetTransform();
            const Vector3 scale = transform.GetWorldScale();
            // 大きさの成分の NaN は std::max が落とすことがあるので、先に見る（大きさの 1 成分が inf だと、ワールド行列の軸に 0 × inf = NaN が入る）
            const float radius = IsFinite(scale) ? std::max({ scale.x, scale.y, scale.z }) * kScaleToFrameRadius : kNaN;
            return SceneViewCameraSphere{ transform.GetWorldPosition(), radius };
        }

        /// @brief Input から、カメラの操作の 1 フレームの入力を詰める（取られている印は Input の問い合わせが当ててある）。
        [[nodiscard]] SceneViewCameraInput ReadMotionInput(const Input& input) {
            SceneViewCameraInput motionInput;
            motionInput.m_left = SceneViewCameraButton{ input.IsMousePressed(MouseButton::Left), input.IsMouseDown(MouseButton::Left) };
            motionInput.m_right = SceneViewCameraButton{ input.IsMousePressed(MouseButton::Right), input.IsMouseDown(MouseButton::Right) };
            motionInput.m_middle = SceneViewCameraButton{ input.IsMousePressed(MouseButton::Middle), input.IsMouseDown(MouseButton::Middle) };
            motionInput.m_isAltDown = input.IsKeyDown(Key::Alt);
            motionInput.m_isShiftDown = input.IsKeyDown(Key::Shift);
            motionInput.m_isWDown = input.IsKeyDown(Key::W);
            motionInput.m_isSDown = input.IsKeyDown(Key::S);
            motionInput.m_isADown = input.IsKeyDown(Key::A);
            motionInput.m_isDDown = input.IsKeyDown(Key::D);
            motionInput.m_isQDown = input.IsKeyDown(Key::Q);
            motionInput.m_isEDown = input.IsKeyDown(Key::E);
            motionInput.m_mouseDelta = input.GetMouseDelta();
            motionInput.m_mouseWheel = input.GetMouseWheel();
            return motionInput;
        }
    } // namespace

    SceneViewCameraController::SceneViewCameraController() = default;

    SceneViewCameraController::~SceneViewCameraController() = default;

    void SceneViewCameraController::Frame(const GameObject& target) {
        // 自分（カメラ）へ寄ると、自分の位置と大きさで自分を動かすことになるので、何もしない
        if (&target == &GetGameObject()) {
            return;
        }
        if (const std::optional<SceneViewCameraSphere> sphere = TryComputeFrameSphere(target)) {
            FrameSphere(sphere->m_center, sphere->m_radius);
        }
    }

    void SceneViewCameraController::FrameSphere(const Vector3& center, float radius) {
        // 向きは変えない（書くのは位置だけ）。引数の確かめと距離の決め方は SceneViewCameraMotion::FrameSphere
        Transform& transform = GetTransform();
        SceneViewCameraPose pose{ transform.GetWorldPosition(), transform.GetWorldRotation() };
        if (m_motion.FrameSphere(center, radius, ComputeLens(), pose)) {
            transform.SetWorldPosition(pose.m_position);
        }
    }

    std::optional<SceneViewCameraSphere> SceneViewCameraController::TryComputeFrameSphere(const GameObject& target) {
        const SceneViewCameraSphere sphere = ComputeFrameSphere(target);
        // F で呼ばれるので、アサートで止めずに知らせるだけにする
        if (!IsFinite(sphere.m_center) || !std::isfinite(sphere.m_radius)) {
            ENGINE_LOG_WARN(std::format("the bounds of the GameObject \"{}\" are not finite; the camera does not move.", target.GetName()));
            return std::nullopt;
        }
        return sphere;
    }

    SceneViewCameraController* SceneViewCameraController::FindActive(Scene& scene) {
        for (SceneViewCameraController* controller : scene.GetComponents<SceneViewCameraController>()) {
            if (controller->IsActiveAndEnabled()) {
                return controller;
            }
        }
        return nullptr;
    }

    void SceneViewCameraController::LateUpdate(float deltaTime) {
        // 姿勢は Transform のワールドの位置と回転（親の下に付けてもよい）。書かれた物だけを写す（入力の無いフレームは、Transform に何も書かない。
        // 平行移動・飛ぶ・寄るは位置だけなので、roll を残す）。回転を先に写す（8c-2 の前と同じ順）
        Transform& transform = GetTransform();
        SceneViewCameraPose pose{ transform.GetWorldPosition(), transform.GetWorldRotation() };
        const SceneViewCameraChange change = m_motion.Update(ReadMotionInput(GetInput()), ComputeLens(), deltaTime, pose);
        if (change.m_isRotationChanged) {
            transform.SetWorldRotation(pose.m_rotation);
        }
        if (change.m_isPositionChanged) {
            transform.SetWorldPosition(pose.m_position);
        }
    }

    void SceneViewCameraController::OnDisable() { m_motion.CancelDrag(); }

    SceneViewCameraLens SceneViewCameraController::ComputeLens() const {
        SceneViewCameraLens lens;
        if (const CameraComponent* camera = GetGameObject().FindComponent<CameraComponent>()) {
            lens.m_fieldOfView = camera->GetFieldOfView();
            lens.m_nearZ = camera->GetNearZ();
        }
        // 画面の大きさ（Release は窓のクライアント領域、Debug は Game の窓の的。8c-1）
        const ViewportInfo& viewport = GetServices().GetViewport();
        lens.m_viewportWidth = viewport.m_width;
        lens.m_viewportHeight = viewport.m_height;
        return lens;
    }

    void SceneViewCameraController::Describe(TypeBuilder<SceneViewCameraController>& t) {
        // 範囲は、セッターのアサートに当たらない所に収める（前のインスペクターの欄と同じ値）
        ENGINE_PROPERTY(t, "moveSpeed", GetMoveSpeed, SetMoveSpeed)
            .Label("移動の速さ", "Move speed")
            .Speed(Fields::kMoveSpeedDragSpeed)
            .DragRange(SceneViewCameraMotion::kMinMoveSpeed, SceneViewCameraMotion::kMaxMoveSpeed).MinExclusive(0.0);
        ENGINE_PROPERTY(t, "fastMultiplier", GetFastMultiplier, SetFastMultiplier)
            .Label("速くする倍率", "Fast multiplier")
            .Speed(Fields::kFastMultiplierDragSpeed)
            .DragRange(Fields::kMinFastMultiplier, Fields::kMaxFastMultiplier).Min(1.0);
        // 欄は 1 ピクセルあたりの度で出す
        ENGINE_PROPERTY(t, "lookSensitivity", GetLookSensitivity, SetLookSensitivity)
            .Label("見回しの感度", "Look sensitivity")
            .Angle(Fields::kLookSensitivityDragSpeedDegrees).DragRangeDegrees(Fields::kMinLookSensitivityDegrees, Fields::kMaxLookSensitivityDegrees).MinExclusive(0.0);
        ENGINE_PROPERTY(t, "zoomStep", GetZoomStep, SetZoomStep).Label("ホイールの寄り", "Zoom step").Speed(Fields::kZoomStepDragSpeed).DragRange(Fields::kMinZoomStep, Fields::kMaxZoomStep).MinExclusive(0.0).MaxExclusive(1.0);
        // カメラは動かさない（次の操作から、この距離の点を注視点にする）。ホイールと Alt + 右ドラッグで変わる、その瞬間の値なので保存しない
        ENGINE_PROPERTY(t, "pivotDistance", GetPivotDistance, SetPivotDistance)
            .Label("注視点の距離", "Pivot distance")
            .Speed(Fields::kPivotDistanceDragSpeed)
            .DragRange(SceneViewCameraMotion::kMinPivotDistance, Fields::kMaxPivotDistance).MinExclusive(0.0)
            .NotSaved();
    }

#if ENGINE_DEBUG_TOOLS
    void SceneViewCameraController::OnDebugGui(IDebugGui& gui) {
        // 値の欄は欄の表（Describe）が出す。ここは操作の説明の 1 行だけ
        const DebugLanguage language = gui.GetLanguage();
        gui.ShowText(SelectDebugText(language, "右ドラッグ: 見回す（+ WASD・QE で飛ぶ、Shift で速く、ホイールで速さ）、ホイール: 寄る、中ドラッグ: 平行移動、Alt + 左: 回り込む、Alt + 右: 寄る",
            "RMB drag: look (+ WASD/QE fly, Shift faster, wheel speed), wheel: zoom, MMB drag: pan, Alt + LMB: orbit, Alt + RMB: dolly"));
    }
#endif

    ENGINE_REGISTER_COMPONENT(SceneViewCameraController, "Camera");
} // namespace Engine
