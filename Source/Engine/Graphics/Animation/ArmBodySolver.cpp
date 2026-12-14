#include "Engine/Graphics/Animation/ArmBodySolver.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>

#include "Engine/Graphics/Animation/ModelPose.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    namespace {
        constexpr int kMaxIterationCount = 3;                                               ///< 押し出しのくり返しの数
        constexpr float kMaxCorrectionRadians = std::numbers::pi_v<float> / 4.0f;           ///< 補正の角度の上限（45 度）
        constexpr float kReleaseTimeConstant = 0.025f;                                      ///< 補正を緩める時定数（秒）
        constexpr float kMinCorrectionRadians = 0.05f * std::numbers::pi_v<float> / 180.0f; ///< これより小さい補正は 0 にする（0.05 度）
        constexpr float kMinDepth = 1.0e-4f;                                                ///< これより浅い食い込みは押し出さない（m）
        constexpr float kMinPerpendicular = 0.2f;                                           ///< 離れる向きの、腕に垂直な成分の下限（腕の向きに近い押し出しで、角度が大きくなりすぎない）
        constexpr float kMinLeverLength = 1.0e-3f;                                          ///< 肩から食い込みの点までの長さの下限（m）
        constexpr float kMinNormalDistance = 1.0e-5f;                                       ///< これより近い点どうしは、離れる向きを胴の中心から決める（m）

        /// @brief 回転の角度（ラジアン。0〜π）。
        [[nodiscard]] float GetRotationAngle(const Quaternion& rotation) {
            const float sine = std::sqrt(rotation.x * rotation.x + rotation.y * rotation.y + rotation.z * rotation.z);
            return 2.0f * std::atan2(sine, std::abs(rotation.w));
        }

        /// @brief 回転を、角度の割合 ratio の回転にする（同じ軸。0 で回転なし、1 でそのまま）。
        [[nodiscard]] Quaternion ScaleRotation(const Quaternion& rotation, float ratio) {
            Quaternion shortest = rotation;
            if (shortest.w < 0.0f) {
                shortest.x = -shortest.x;
                shortest.y = -shortest.y;
                shortest.z = -shortest.z;
                shortest.w = -shortest.w;
            }
            return Slerp(Quaternion::Identity(), shortest, ratio).Normalized();
        }

        [[nodiscard]] bool IsSameRotation(const Quaternion& a, const Quaternion& b) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }

        [[nodiscard]] bool IsIdentity(const Quaternion& rotation) { return IsSameRotation(rotation, Quaternion::Identity()); }

        [[nodiscard]] Vector3 GetPosition(const Matrix& matrix) { return matrix.TransformPoint(Vector3::Zero()); }

        /// @brief 2 本の線分の、いちばん近い点の組（線分の長さ 0 も扱う）。
        void FindClosestPoints(const Vector3& start1, const Vector3& end1, const Vector3& start2, const Vector3& end2, Vector3& outPoint1, Vector3& outPoint2) {
            constexpr float kEpsilon = 1.0e-8f;
            const Vector3 direction1 = end1 - start1;
            const Vector3 direction2 = end2 - start2;
            const Vector3 offset = start1 - start2;
            const float length1 = direction1.LengthSquared();
            const float length2 = direction2.LengthSquared();
            const float f = direction2.Dot(offset);
            float s = 0.0f;
            float t = 0.0f;
            if (length1 <= kEpsilon && length2 <= kEpsilon) {
                // どちらも点
            }
            else if (length1 <= kEpsilon) {
                t = std::clamp(f / length2, 0.0f, 1.0f);
            }
            else {
                const float c = direction1.Dot(offset);
                if (length2 <= kEpsilon) {
                    s = std::clamp(-c / length1, 0.0f, 1.0f);
                }
                else {
                    const float b = direction1.Dot(direction2);
                    const float denominator = length1 * length2 - b * b;
                    s = denominator > kEpsilon ? std::clamp((b * f - c * length2) / denominator, 0.0f, 1.0f) : 0.0f;
                    t = (b * s + f) / length2;
                    if (t < 0.0f) {
                        t = 0.0f;
                        s = std::clamp(-c / length1, 0.0f, 1.0f);
                    }
                    else if (t > 1.0f) {
                        t = 1.0f;
                        s = std::clamp((b - c) / length1, 0.0f, 1.0f);
                    }
                }
            }
            outPoint1 = start1 + direction1 * s;
            outPoint2 = start2 + direction2 * t;
        }

        /// @brief モデルの空間の当たりの形（線分を半径で太らせた形。球は始めと終わりが同じ）。
        struct Shape final {
            Vector3 m_start;
            Vector3 m_end;
            float m_radius = 0.0f;
        };

        /// @brief いちばん深い食い込み。
        struct Contact final {
            float m_depth = 0.0f;
            Vector3 m_armPoint; ///< 腕の線分の上の点（モデルの空間）
            Vector3 m_normal;   ///< 体から離れる向き（長さ 1）
        };

        /// @brief 腕の線分と体の当たりの、いちばん深い食い込み（無ければ深さ 0）。
        [[nodiscard]] Contact FindDeepestContact(const Vector3& shoulder, const Vector3& elbow, const Vector3& wrist, const Vector3& tip, const ModelBodyArm& arm,
            std::span<const Shape> shapes, float margin, const Vector3& torsoCenter) {
            const std::array<Shape, 3> segments = {
                Shape{ shoulder + (elbow - shoulder) * ModelBodyArm::kUpperArmRootTrimRatio, elbow, arm.m_upperArmRadius },
                Shape{ elbow, wrist, arm.m_lowerArmRadius },
                Shape{ wrist, tip, arm.m_handRadius },
            };
            Contact deepest;
            for (const Shape& segment : segments) {
                for (const Shape& shape : shapes) {
                    Vector3 armPoint;
                    Vector3 bodyPoint;
                    FindClosestPoints(segment.m_start, segment.m_end, shape.m_start, shape.m_end, armPoint, bodyPoint);
                    const float distance = (armPoint - bodyPoint).Length();
                    const float depth = segment.m_radius + shape.m_radius + margin - distance;
                    if (depth <= deepest.m_depth) {
                        continue;
                    }
                    Vector3 normal = distance > kMinNormalDistance ? (armPoint - bodyPoint) * (1.0f / distance) : Vector3::Zero();
                    if (normal.LengthSquared() == 0.0f) {
                        // 中心の線の上: 胴の中心から腕の点への水平の向き（それも 0 なら右）
                        Vector3 outward = armPoint - torsoCenter;
                        outward.y = 0.0f;
                        normal = outward.Normalized();
                        if (normal.LengthSquared() == 0.0f) {
                            normal = Vector3::Right();
                        }
                    }
                    deepest.m_depth = depth;
                    deepest.m_armPoint = armPoint;
                    deepest.m_normal = normal;
                }
            }
            return deepest;
        }

        /// @brief 上腕のポーズの空間（ポーズの回転が効く軸）と、モデルの空間の間の向きの移し。
        /// @note  一般の骨のモデルの回転は「休みのモデルの回転 × ポーズの回転 × X」（X = 親の休みのモデルの回転の逆 × 親の今のモデルの回転。行ベクトルの順）。
        ///        モデルの空間で後ろに掛ける回転 R は、ポーズの回転の後ろに掛ける X × R × X⁻¹ と同じ（向き v は、v × X⁻¹ でポーズの空間へ移る）。
        struct PoseSpace final {
            Matrix m_parentModel = Matrix::Identity();
            Matrix m_parentModelInverse = Matrix::Identity();
            Quaternion m_parentRest = Quaternion::Identity();
            Quaternion m_parentRestInverse = Quaternion::Identity();

            [[nodiscard]] Vector3 ToPose(const Vector3& direction) const { return m_parentRest.Rotate(m_parentModelInverse.TransformDirection(direction)); }
            [[nodiscard]] Vector3 FromPose(const Vector3& direction) const { return m_parentModel.TransformDirection(m_parentRestInverse.Rotate(direction)); }
        };
    } // namespace

    void ArmBodySolver::Reset() { m_arms = {}; }

    bool ArmBodySolver::Update(const ModelSkeleton& skeleton, const ModelBodyColliders& colliders, ModelPose& pose, float deltaSeconds, float margin) {
        const std::span<const ModelBone> bones = skeleton.GetBones();
        if (colliders.GetBoneCount() != bones.size()) {
            Reset();
            return false;
        }
        const float spacing = std::isfinite(margin) && margin > 0.0f ? margin : 0.0f;
        // 体の当たりを、今の骨の行列でモデルの空間へ移す
        std::vector<Shape> shapes;
        shapes.reserve(colliders.GetCapsules().size() + colliders.GetSpheres().size());
        Vector3 torsoCenter = Vector3::Zero();
        for (const ModelBodyCapsule& capsule : colliders.GetCapsules()) {
            const Matrix& model = pose.GetModelMatrix(capsule.m_bone);
            shapes.push_back(Shape{ model.TransformPoint(capsule.m_start), model.TransformPoint(capsule.m_end), capsule.m_radius });
        }
        for (const ModelBodySphere& sphere : colliders.GetSpheres()) {
            const Vector3 center = pose.GetModelMatrix(sphere.m_bone).TransformPoint(sphere.m_center);
            shapes.push_back(Shape{ center, center, sphere.m_radius });
        }
        for (const Shape& shape : shapes) {
            torsoCenter = torsoCenter + (shape.m_start + shape.m_end) * 0.5f;
        }
        if (!shapes.empty()) {
            torsoCenter = torsoCenter * (1.0f / static_cast<float>(shapes.size()));
        }
        const float decay = std::isfinite(deltaSeconds) && deltaSeconds > 0.0f ? std::exp(-deltaSeconds / kReleaseTimeConstant) : 1.0f;

        bool isChanged = false;
        for (std::size_t side = 0; side < m_arms.size(); ++side) {
            ArmState& state = m_arms[side];
            const ModelBodyArm* arm = colliders.FindArm(static_cast<BodyArmSide>(side));
            if (arm == nullptr || arm->m_upperArm >= bones.size() || arm->m_lowerArm >= bones.size() || arm->m_hand >= bones.size()) {
                state = {};
                continue;
            }
            const std::uint32_t upperArm = arm->m_upperArm;
            BoneLocalPose local = pose.GetLocal(upperArm);
            // 前のフレームに書いた回転のままなら、覚えた元の回転に掛け直す（補正を重ねない）。モーションが書き直していれば、それが元
            const bool isWrittenByUs = state.m_hasWritten && IsSameRotation(local.m_rotation, state.m_writtenRotation);
            const Quaternion base = isWrittenByUs ? state.m_baseRotation : local.m_rotation;
            const Quaternion evaluated = isWrittenByUs ? state.m_correction : Quaternion::Identity(); // 今の行列に入っている補正
            // 前の補正を緩める
            Quaternion correction = Quaternion::Identity();
            if (!IsIdentity(state.m_correction)) {
                correction = ScaleRotation(state.m_correction, decay);
                if (GetRotationAngle(correction) < kMinCorrectionRadians) {
                    correction = Quaternion::Identity();
                }
            }

            PoseSpace space;
            if (const std::int32_t parent = bones[upperArm].m_parentIndex; parent >= 0) {
                space.m_parentModel = pose.GetModelMatrix(static_cast<std::uint32_t>(parent));
                space.m_parentModelInverse = space.m_parentModel.Inverse();
            }
            space.m_parentRestInverse = skeleton.GetParentRestModelRotationInverse(upperArm);
            space.m_parentRest = space.m_parentRestInverse.Inverse();

            // 今の行列の腕の点を、緩めた補正の姿勢へ回す（肩を中心に）
            const Vector3 shoulder = GetPosition(pose.GetModelMatrix(upperArm));
            const Matrix& handModel = pose.GetModelMatrix(arm->m_hand);
            Vector3 elbow = GetPosition(pose.GetModelMatrix(arm->m_lowerArm));
            Vector3 wrist = GetPosition(handModel);
            Vector3 tip = handModel.TransformPoint(arm->m_handTip);
            if (!IsSameRotation(evaluated, correction)) {
                const Quaternion change = evaluated.Inverse() * correction;
                for (Vector3* point : { &elbow, &wrist, &tip }) {
                    *point = shoulder + space.FromPose(change.Rotate(space.ToPose(*point - shoulder)));
                }
            }

            // 食い込みを押し出す（肩を中心に、食い込みの点を離れる向きへ動かす回転を足す）
            for (int iteration = 0; iteration < kMaxIterationCount; ++iteration) {
                const Contact contact = FindDeepestContact(shoulder, elbow, wrist, tip, *arm, shapes, spacing, torsoCenter);
                if (contact.m_depth <= kMinDepth) {
                    break;
                }
                const Vector3 lever = contact.m_armPoint - shoulder;
                const float leverLength = lever.Length();
                if (leverLength < kMinLeverLength) {
                    break;
                }
                const Vector3 leverDirection = lever * (1.0f / leverLength);
                const Vector3 perpendicular = contact.m_normal - leverDirection * contact.m_normal.Dot(leverDirection);
                const float perpendicularLength = perpendicular.Length();
                const Vector3 axis = lever.Cross(perpendicular).Normalized();
                if (perpendicularLength < kMinLeverLength || axis.LengthSquared() == 0.0f) {
                    break;
                }
                float angle = std::atan2(contact.m_depth, leverLength * std::max(perpendicularLength, kMinPerpendicular));
                Quaternion step = Quaternion::FromAxisAngle(axis, angle);
                if ((step.Rotate(lever) - lever).Dot(contact.m_normal) < 0.0f) {
                    angle = -angle;
                    step = Quaternion::FromAxisAngle(axis, angle);
                }
                Quaternion next = (correction * Quaternion::FromAxisAngle(space.ToPose(axis), angle)).Normalized();
                const float nextAngle = GetRotationAngle(next);
                if (nextAngle > kMaxCorrectionRadians) {
                    next = ScaleRotation(next, kMaxCorrectionRadians / nextAngle);
                    correction = next;
                    break;
                }
                correction = next;
                for (Vector3* point : { &elbow, &wrist, &tip }) {
                    *point = shoulder + step.Rotate(*point - shoulder);
                }
            }

            // 上腕のポーズに書く（補正が 0 なら、元の回転をそのまま）
            const Quaternion written = IsIdentity(correction) ? base : (base * correction).Normalized();
            if (!IsSameRotation(written, local.m_rotation)) {
                local.m_rotation = written;
                pose.SetLocal(upperArm, local);
                isChanged = true;
            }
            state.m_correction = correction;
            state.m_baseRotation = base;
            state.m_writtenRotation = pose.GetLocal(upperArm).m_rotation;
            state.m_upperArm = upperArm;
            state.m_hasWritten = true;
        }
        return isChanged;
    }

    bool ArmBodySolver::Restore(const ModelSkeleton& skeleton, ModelPose& pose) {
        const std::size_t boneCount = skeleton.GetBones().size();
        bool isChanged = false;
        for (const ArmState& state : m_arms) {
            if (!state.m_hasWritten || state.m_upperArm >= boneCount) {
                continue;
            }
            BoneLocalPose local = pose.GetLocal(state.m_upperArm);
            if (!IsSameRotation(local.m_rotation, state.m_writtenRotation) || IsSameRotation(local.m_rotation, state.m_baseRotation)) {
                continue;
            }
            local.m_rotation = state.m_baseRotation;
            pose.SetLocal(state.m_upperArm, local);
            isChanged = true;
        }
        Reset();
        return isChanged;
    }

    float ArmBodySolver::GetCorrectionDegrees(BodyArmSide side) const {
        const auto index = static_cast<std::size_t>(side);
        return index < m_arms.size() ? GetRotationAngle(m_arms[index].m_correction) * 180.0f / std::numbers::pi_v<float> : 0.0f;
    }

    bool ArmBodySolver::HasCorrection() const {
        return std::any_of(m_arms.begin(), m_arms.end(), [](const ArmState& state) { return !IsIdentity(state.m_correction); });
    }
} // namespace Engine
