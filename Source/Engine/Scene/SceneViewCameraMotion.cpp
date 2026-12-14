#include "Engine/Scene/SceneViewCameraMotion.h"

#include <algorithm>
#include <cmath>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"

namespace Engine {
    namespace {
        /// @brief 見回しと回り込みの pitch の範囲（真上と真下の少し手前で止める。越えると上下が裏返る）。
        constexpr float kMaxPitch = Math::ToRadians(89.0f);

        /// @brief 前の向きの水平の成分の長さがこれより小さい（ほぼ真上か真下を向いている）ときは、右の向きから yaw を出す
        ///        （水平の成分が小さすぎて、向きが定まらないため）。
        constexpr float kMinHorizontalLength = 1.0e-3f;

        /// @brief ホイールの 1 ノッチで、移動の速さに掛ける倍率。
        constexpr float kMoveSpeedStepPerNotch = 1.2f;

        /// @brief 平行移動で Shift を押している間に掛ける倍率。
        constexpr float kPanFastMultiplier = 4.0f;

        /// @brief Alt + 右ドラッグで、1 ピクセルの動きで注視点の距離を縮める割合。
        constexpr float kDollyRatePerPixel = 0.003f;

        /// @brief 選んだ物へ寄るときの球の半径の下限（とても小さな物や大きさ 0 の物でも、距離が 0 にならないように。メートル）。
        constexpr float kMinFrameRadius = 0.01f;

        /// @brief 選んだ物へ寄るときの距離の下限に使う、近い面の倍率（距離は 半径 + 近い面 × この値 以上。物の手前が近い面で切れないように）。
        constexpr float kFrameNearZMultiplier = 2.0f;

        /// @brief 姿勢の前・右・上の向き（Transform::Forward / Right / Up と同じ出し方）。
        [[nodiscard]] Vector3 GetForward(const SceneViewCameraPose& pose) { return pose.m_rotation.Rotate(Vector3::Forward()); }
        [[nodiscard]] Vector3 GetRight(const SceneViewCameraPose& pose) { return pose.m_rotation.Rotate(Vector3::Right()); }
        [[nodiscard]] Vector3 GetUp(const SceneViewCameraPose& pose) { return pose.m_rotation.Rotate(Vector3::Up()); }

        /// @brief 今の向きから yaw と pitch を出し、マウスの動きの分だけ回した向き（roll は 0）。
        /// @param pose        回す姿勢（前と右の向きを読む）
        /// @param delta       マウスの動き（ピクセル。右へ動かすと右を、下へ動かすと下を向く）
        /// @param sensitivity 1 ピクセルで回す角度（ラジアン）
        /// @return ワールドの回転（pitch は ±89 度に収める）
        [[nodiscard]] Quaternion ComputeTurnedRotation(const SceneViewCameraPose& pose, const Vector2& delta, float sensitivity) {
            // FromEuler(pitch, yaw, 0) の前は (cos(pitch) sin(yaw), -sin(pitch), cos(pitch) cos(yaw))、右は (cos(yaw), 0, -sin(yaw))
            const Vector3 forward = GetForward(pose);
            const float horizontalLength = std::sqrt(forward.x * forward.x + forward.z * forward.z);
            float yaw = 0.0f;
            if (horizontalLength >= kMinHorizontalLength) {
                yaw = std::atan2(forward.x, forward.z);
            }
            else {
                const Vector3 right = GetRight(pose);
                yaw = std::atan2(-right.z, right.x);
            }
            const float pitch = std::asin(std::clamp(-forward.y, -1.0f, 1.0f));
            const float turnedPitch = std::clamp(pitch + delta.y * sensitivity, -kMaxPitch, kMaxPitch);
            return Quaternion::FromEuler(turnedPitch, yaw + delta.x * sensitivity, 0.0f);
        }

        /// @brief 注視点の距離に factor を掛け、下限と上限で止める（セッターで範囲の外にした距離からは、範囲と逆の向きへ跳ばない。下限より小さい距離からは
        ///        寄る向きに、上限より大きい距離からは離れる向きに動かさない。上限は 8 の段の書き残しで足した）。
        [[nodiscard]] float ScalePivotDistance(float pivotDistance, float factor) {
            return std::clamp(pivotDistance * factor, std::min(SceneViewCameraMotion::kMinPivotDistance, pivotDistance),
                std::max(SceneViewCameraMotion::kMaxPivotDistance, pivotDistance));
        }
    } // namespace

    void SceneViewCameraMotion::SetMoveSpeed(float moveSpeed) {
        const bool isValid = moveSpeed > 0.0f && std::isfinite(moveSpeed);
        ENGINE_ASSERT(isValid, "Move speed must be positive and finite.");
        if (isValid) {
            m_moveSpeed = moveSpeed;
        }
    }

    void SceneViewCameraMotion::SetFastMultiplier(float fastMultiplier) {
        const bool isValid = fastMultiplier >= 1.0f && std::isfinite(fastMultiplier);
        ENGINE_ASSERT(isValid, "Fast multiplier must be finite and at least 1.");
        if (isValid) {
            m_fastMultiplier = fastMultiplier;
        }
    }

    void SceneViewCameraMotion::SetLookSensitivity(float radiansPerPixel) {
        const bool isValid = radiansPerPixel > 0.0f && std::isfinite(radiansPerPixel);
        ENGINE_ASSERT(isValid, "Look sensitivity must be positive and finite.");
        if (isValid) {
            m_lookSensitivity = radiansPerPixel;
        }
    }

    void SceneViewCameraMotion::SetZoomStep(float zoomStep) {
        // NaN はどちらの比べも false になるので、ここで落ちる
        const bool isValid = zoomStep > 0.0f && zoomStep < 1.0f;
        ENGINE_ASSERT(isValid, "Zoom step must be greater than 0 and less than 1.");
        if (isValid) {
            m_zoomStep = zoomStep;
        }
    }

    void SceneViewCameraMotion::SetPivotDistance(float pivotDistance) {
        const bool isValid = pivotDistance > 0.0f && std::isfinite(pivotDistance);
        ENGINE_ASSERT(isValid, "Pivot distance must be positive and finite.");
        if (isValid) {
            m_pivotDistance = pivotDistance;
        }
    }

    SceneViewCameraChange SceneViewCameraMotion::Update(const SceneViewCameraInput& input, const SceneViewCameraLens& lens, float deltaTime, SceneViewCameraPose& pose) {
        SceneViewCameraChange change;
        // 書いた姿勢が有限でなかったときに戻す値（下の終わりで見る。8c-2 の ③）
        const SceneViewCameraPose poseBefore = pose;
        const float pivotDistanceBefore = m_pivotDistance;
        // ドラッグしていたボタンが離れたら終える（使う側の入力が取られたときも、押していないことになって終わる）
        if (m_dragMode != DragMode::None) {
            const SceneViewCameraButton& dragButton = m_dragButton == DragButton::Right ? input.m_right : (m_dragButton == DragButton::Middle ? input.m_middle : input.m_left);
            if (!dragButton.m_isDown) {
                m_dragMode = DragMode::None;
            }
        }
        if (m_dragMode == DragMode::None) {
            // 押したフレームは動きを使わない（窓の外から入ってきた直後の、位置の跳びを使わないため）
            if (TryStartDrag(input)) {
                return change;
            }
        }
        else if (m_dragMode == DragMode::PendingOrbit) {
            // Alt が見えたら回り込みに移す。移ったフレームの動きは使わない
            if (input.m_isAltDown) {
                m_dragMode = DragMode::Orbit;
            }
            return change;
        }

        const Vector2& delta = input.m_mouseDelta;
        switch (m_dragMode) {
        case DragMode::None:
            Zoom(input.m_mouseWheel, pose, change);
            break;
        case DragMode::Look:
            // 向きを変えてから、速さを変え、新しい向きで進む
            Look(delta, pose, change);
            ChangeMoveSpeed(input.m_mouseWheel);
            Fly(input, deltaTime, pose, change);
            break;
        case DragMode::Pan:
            Pan(delta, input.m_isShiftDown, lens, pose, change);
            break;
        case DragMode::Orbit:
            Orbit(delta, pose, change);
            break;
        case DragMode::Dolly:
            Dolly(delta, pose, change);
            break;
        case DragMode::PendingOrbit:
            break;
        }
        // 書いた位置か回転が有限でなければ、姿勢も注視点の距離も変えずに戻る（注視点の距離がとても大きいと、平行移動の量と、寄るときの位置が float で溢れる。
        // 姿勢を受け取る Transform は、有限かを確かめない。8c-2 の ③）
        if ((change.m_isPositionChanged && !IsFinite(pose.m_position)) || (change.m_isRotationChanged && !IsFinite(pose.m_rotation))) {
            pose = poseBefore;
            m_pivotDistance = pivotDistanceBefore;
            return SceneViewCameraChange{};
        }
        return change;
    }

    bool SceneViewCameraMotion::FrameSphere(const Vector3& center, float radius, const SceneViewCameraLens& lens, SceneViewCameraPose& pose) {
        const bool isValid = IsFinite(center) && radius >= 0.0f && std::isfinite(radius);
        ENGINE_ASSERT(isValid, "Frame sphere must have a finite center and a finite, non-negative radius.");
        if (!isValid) {
            return false;
        }
        const float frameRadius = std::max(radius, kMinFrameRadius);
        // 横の画角は、縦の画角と画面の縦横比から出す（画面の大きさが 0 なら縦横比 1）。縦長の画面では横の方が狭いので、狭い方で収める
        const int width = lens.m_viewportWidth;
        const int height = lens.m_viewportHeight;
        const float aspect = (width > 0 && height > 0) ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
        const float horizontalFieldOfView = 2.0f * std::atan(std::tan(lens.m_fieldOfView * 0.5f) * aspect);
        const float halfAngle = std::min(lens.m_fieldOfView, horizontalFieldOfView) * 0.5f;
        // 球が画角に収まる距離。小さな物は、手前が近い面で切れないように、半径 + 近い面 × 2 より近づけない
        const float distance = std::max(frameRadius / std::sin(halfAngle), frameRadius + lens.m_nearZ * kFrameNearZMultiplier);
        // 向きは変えない
        const Vector3 position = center - GetForward(pose) * distance;
        if (!std::isfinite(distance) || !IsFinite(position)) {
            return false;
        }
        pose.m_position = position;
        m_pivotDistance = distance;
        return true;
    }

    bool SceneViewCameraMotion::TryStartDrag(const SceneViewCameraInput& input) {
        // 押して同じフレームに離したボタンでは始めない
        const auto isStarted = [](const SceneViewCameraButton& button) { return button.m_isPressed && button.m_isDown; };
        if (isStarted(input.m_right)) {
            m_dragMode = input.m_isAltDown ? DragMode::Dolly : DragMode::Look;
            m_dragButton = DragButton::Right;
            return true;
        }
        if (isStarted(input.m_middle)) {
            m_dragMode = DragMode::Pan;
            m_dragButton = DragButton::Middle;
            return true;
        }
        if (isStarted(input.m_left)) {
            // 入力欄を使っている間は、押したフレームの Alt が見えないことがある（使う側のキーの印は、前のフレームの入力欄で決まる）ので、
            // Alt の見えない左は回り込みにせず、Alt を待つ。「手」の道具（m_isLeftPan。8c-2c）の間は、Alt の無い左を平行移動にする
            m_dragMode = input.m_isAltDown ? DragMode::Orbit : (input.m_isLeftPan ? DragMode::Pan : DragMode::PendingOrbit);
            m_dragButton = DragButton::Left;
            return true;
        }
        return false;
    }

    void SceneViewCameraMotion::Look(const Vector2& delta, SceneViewCameraPose& pose, SceneViewCameraChange& change) const {
        if (delta == Vector2::Zero()) {
            return;
        }
        pose.m_rotation = ComputeTurnedRotation(pose, delta, m_lookSensitivity);
        change.m_isRotationChanged = true;
    }

    void SceneViewCameraMotion::Orbit(const Vector2& delta, SceneViewCameraPose& pose, SceneViewCameraChange& change) const {
        if (delta == Vector2::Zero()) {
            return;
        }
        const Vector3 pivot = pose.m_position + GetForward(pose) * m_pivotDistance;
        pose.m_rotation = ComputeTurnedRotation(pose, delta, m_lookSensitivity);
        pose.m_position = pivot - GetForward(pose) * m_pivotDistance;
        change.m_isRotationChanged = true;
        change.m_isPositionChanged = true;
    }

    void SceneViewCameraMotion::Fly(const SceneViewCameraInput& input, float deltaTime, SceneViewCameraPose& pose, SceneViewCameraChange& change) const {
        // カメラのローカルの向き（x が右、y が上、z が前）で足し、斜めでも同じ速さにする
        Vector3 direction;
        if (input.m_isDDown) {
            direction.x += 1.0f;
        }
        if (input.m_isADown) {
            direction.x -= 1.0f;
        }
        if (input.m_isEDown) {
            direction.y += 1.0f;
        }
        if (input.m_isQDown) {
            direction.y -= 1.0f;
        }
        if (input.m_isWDown) {
            direction.z += 1.0f;
        }
        if (input.m_isSDown) {
            direction.z -= 1.0f;
        }
        const float speed = input.m_isShiftDown ? m_moveSpeed * m_fastMultiplier : m_moveSpeed;
        const float distance = speed * deltaTime;
        // 向きが打ち消し合ったフレームと、進む長さが 0（時間を止めている）か NaN のフレームは書かない
        if (direction.LengthSquared() == 0.0f || !(distance > 0.0f)) {
            return;
        }
        const Vector3 unit = direction.Normalized();
        const Vector3 move = GetRight(pose) * unit.x + GetUp(pose) * unit.y + GetForward(pose) * unit.z;
        pose.m_position = pose.m_position + move * distance;
        change.m_isPositionChanged = true;
    }

    void SceneViewCameraMotion::Pan(const Vector2& delta, bool isFast, const SceneViewCameraLens& lens, SceneViewCameraPose& pose, SceneViewCameraChange& change) const {
        const int height = lens.m_viewportHeight;
        if (delta == Vector2::Zero() || height <= 0) {
            return;
        }
        // 注視点の深さでの 1 ピクセルの長さ（画面の縦の長さ = 2 × 距離 × tan(縦の画角 / 2)）。物をカーソルに付いてこさせるので、カメラは逆へ動く
        float pixelLength = 2.0f * m_pivotDistance * std::tan(lens.m_fieldOfView * 0.5f) / static_cast<float>(height);
        if (isFast) {
            pixelLength *= kPanFastMultiplier;
        }
        const Vector3 offset = (GetRight(pose) * -delta.x + GetUp(pose) * delta.y) * pixelLength;
        pose.m_position = pose.m_position + offset;
        change.m_isPositionChanged = true;
    }

    void SceneViewCameraMotion::Zoom(float notches, SceneViewCameraPose& pose, SceneViewCameraChange& change) {
        if (notches == 0.0f) {
            return;
        }
        // 奥へ回す（正）と、ノッチの数だけ (1 - 割合) を掛けて寄る。手前へ回す（負）と、同じ値で割って離れる
        MoveToPivotDistance(ScalePivotDistance(m_pivotDistance, std::pow(1.0f - m_zoomStep, notches)), pose, change);
    }

    void SceneViewCameraMotion::Dolly(const Vector2& delta, SceneViewCameraPose& pose, SceneViewCameraChange& change) {
        if (delta == Vector2::Zero()) {
            return;
        }
        // 縦と横の大きい方の軸の符号 × 動きの長さ（斜めに動かしても打ち消し合わない。窓の座標は y が下向きなので、右か下へ動かすと正で寄る）
        const float major = std::abs(delta.x) >= std::abs(delta.y) ? delta.x : delta.y;
        const float amount = (major > 0.0f ? 1.0f : -1.0f) * delta.Length();
        // 掛ける値が 0 以下になる（1 フレームで大きく寄る）ときも、下限で止まる
        MoveToPivotDistance(ScalePivotDistance(m_pivotDistance, 1.0f - kDollyRatePerPixel * amount), pose, change);
    }

    void SceneViewCameraMotion::ChangeMoveSpeed(float notches) {
        if (notches == 0.0f) {
            return;
        }
        // 奥へ回す（正）と、ノッチの数だけ 1.2 を掛けて速くする。手前へ回す（負）と、1.2 で割って遅くする。
        // セッターで範囲の外にした速さからは、範囲と逆の向きへ跳ばない（範囲の端を、今の速さまで広げて収める）
        const float speed = m_moveSpeed * std::pow(kMoveSpeedStepPerNotch, notches);
        m_moveSpeed = std::clamp(speed, std::min(kMinMoveSpeed, m_moveSpeed), std::max(kMaxMoveSpeed, m_moveSpeed));
    }

    void SceneViewCameraMotion::MoveToPivotDistance(float pivotDistance, SceneViewCameraPose& pose, SceneViewCameraChange& change) {
        // 同じ値なら書かない（下限で止まっているときに、位置を書き直して誤差を足さない）
        if (pivotDistance == m_pivotDistance || !std::isfinite(pivotDistance)) {
            return;
        }
        pose.m_position = pose.m_position + GetForward(pose) * (m_pivotDistance - pivotDistance);
        m_pivotDistance = pivotDistance;
        change.m_isPositionChanged = true;
    }

    Matrix MakeSceneViewCameraView(const SceneViewCameraPose& pose) { return Matrix::LookTo(pose.m_position, GetForward(pose), GetUp(pose)); }

    std::optional<SceneViewCameraPose> TryMakeSceneViewCameraPose(const Matrix& view) {
        bool isInvertible = false;
        const Matrix world = view.Inverse(&isInvertible);
        if (!isInvertible) {
            return std::nullopt;
        }
        // view の逆行列は、カメラのワールドの行列（行優先。行 0 が右、行 1 が上、行 2 が前、行 3 が位置）
        const Vector3 up(world.Get(1, 0), world.Get(1, 1), world.Get(1, 2));
        const Vector3 forward(world.Get(2, 0), world.Get(2, 1), world.Get(2, 2));
        const Vector3 position(world.Get(3, 0), world.Get(3, 1), world.Get(3, 2));
        if (!IsFinite(up) || !IsFinite(forward) || !IsFinite(position) || !(forward.LengthSquared() > 0.0f) || !(up.LengthSquared() > 0.0f)) {
            return std::nullopt;
        }
        const Quaternion rotation = Quaternion::LookRotation(forward, up);
        if (!IsFinite(rotation)) {
            return std::nullopt;
        }
        return SceneViewCameraPose{ position, rotation };
    }

    Matrix ChangeProjectionAspect(const Matrix& projection, float aspect) {
        if (!(aspect > 0.0f) || !std::isfinite(aspect)) {
            return projection;
        }
        Matrix changed = projection;
        changed.Set(0, 0, projection.Get(1, 1) / aspect);
        return changed;
    }

    bool TryReadPerspectiveLens(const Matrix& projection, SceneViewCameraLens& lens) {
        // Matrix::Perspective（行優先の左手系）は、(1, 1) = 1 / tan(画角 / 2)、(2, 2) = 遠い面 / (遠い面 − 近い面)、(3, 2) = −近い面 × (2, 2)
        const float scaleY = projection.Get(1, 1);
        const float depthScale = projection.Get(2, 2);
        const float fieldOfView = scaleY > 0.0f ? 2.0f * std::atan(1.0f / scaleY) : 0.0f;
        const float nearZ = depthScale != 0.0f ? -projection.Get(3, 2) / depthScale : 0.0f;
        if (!(fieldOfView > 0.0f && fieldOfView < Math::kPi) || !std::isfinite(fieldOfView) || !(nearZ > 0.0f) || !std::isfinite(nearZ)) {
            return false;
        }
        lens.m_fieldOfView = fieldOfView;
        lens.m_nearZ = nearZ;
        return true;
    }
} // namespace Engine
