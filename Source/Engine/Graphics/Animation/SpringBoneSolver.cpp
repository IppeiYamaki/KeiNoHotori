#include "Engine/Graphics/Animation/SpringBoneSolver.h"

#include <algorithm>
#include <cmath>

#include "Engine/Graphics/Animation/ModelPose.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Animation/ModelSpringBones.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/Quaternion.h"

namespace Engine {
    namespace {
        /// @brief 1 つの刻みの長さの上限（秒。推測: 60 Hz の刻みで揺れ方をそろえる）。
        constexpr float kMaxStepSeconds = 1.0f / 60.0f;
        /// @brief 1 フレームの刻みの数の上限（止まったフレームの後で、計算が膨らまないように）。
        constexpr int kMaxStepCount = 8;
        /// @brief 関節の頭がこの距離（m）より大きく動いたら、置き直す（PMX の揺れものと同じ 1 m）。
        constexpr float kTeleportDistance = 1.0f;

        [[nodiscard]] Vector3 GetTranslation(const Matrix& matrix) { return { matrix.Get(3, 0), matrix.Get(3, 1), matrix.Get(3, 2) }; }

        /// @brief 平行移動を 0 にした行列（回転と大きさだけ）。
        [[nodiscard]] Matrix WithoutTranslation(const Matrix& matrix) {
            Matrix result = matrix;
            result.Set(3, 0, 0.0f);
            result.Set(3, 1, 0.0f);
            result.Set(3, 2, 0.0f);
            return result;
        }

        /// @brief 平行移動を置き替えた行列。
        [[nodiscard]] Matrix WithTranslation(const Matrix& matrix, const Vector3& translation) {
            Matrix result = matrix;
            result.Set(3, 0, translation.x);
            result.Set(3, 1, translation.y);
            result.Set(3, 2, translation.z);
            return result;
        }

        /// @brief 長さ 1 にした向き（長さが 0 に近いか、有限でなければ fallback）。
        [[nodiscard]] Vector3 NormalizeOr(const Vector3& value, const Vector3& fallback) {
            const float lengthSquared = value.LengthSquared();
            return lengthSquared > 1.0e-12f && std::isfinite(lengthSquared) ? value.Normalized() : fallback;
        }
    } // namespace

    void SpringBoneSolver::Update(const ModelSkeleton& skeleton, const ModelSpringBones& springs, ModelPose& pose, const Matrix& objectWorld, float deltaSeconds,
        const SpringBoneTuning& tuning) {
        const std::span<const ModelBone> bones = skeleton.GetBones();
        const std::span<const ModelSpringJoint> joints = springs.GetJoints();
        ENGINE_ASSERT(springs.GetBoneCount() == bones.size(), "The spring bone table must be made for the skeleton.");
        if (springs.GetBoneCount() != bones.size()) {
            return;
        }
        if (m_springs != &springs || m_joints.size() != joints.size() || m_jointAncestors.size() != bones.size()) {
            m_springs = &springs;
            m_isInitialized = false;
            // 関節でない骨の、いちばん近い関節の骨の祖先（9m8b。VRM 1.0 の尾のノードなど。0.x では、どの骨も -1 になる）
            std::vector<bool> isJointBone(bones.size(), false);
            for (const ModelSpringJoint& joint : joints) {
                isJointBone[joint.m_bone] = true;
            }
            m_jointAncestors.assign(bones.size(), -1);
            for (std::size_t bone = 0; bone < bones.size(); ++bone) {
                if (isJointBone[bone]) {
                    continue;
                }
                for (std::int32_t parent = bones[bone].m_parentIndex; parent >= 0; parent = bones[static_cast<std::size_t>(parent)].m_parentIndex) {
                    if (isJointBone[static_cast<std::size_t>(parent)]) {
                        m_jointAncestors[bone] = parent;
                        break;
                    }
                }
            }
        }
        m_joints.resize(joints.size());
        m_worldHeads.resize(joints.size());
        m_worldTails.resize(joints.size());
        m_updatedModels.resize(bones.size());
        m_isUpdated.assign(bones.size(), false);

        int stepCount = 0;
        float stepSeconds = 0.0f;
        if (deltaSeconds > 0.0f && std::isfinite(deltaSeconds)) {
            stepCount = std::clamp(static_cast<int>(std::ceil(deltaSeconds / kMaxStepSeconds - 1.0e-4f)), 1, kMaxStepCount);
            stepSeconds = deltaSeconds / static_cast<float>(stepCount);
        }
        const float stiffnessScale = std::max(tuning.m_stiffnessScale, 0.0f);
        const float gravityScale = std::max(tuning.m_gravityScale, 0.0f);
        const float dragScale = std::max(tuning.m_dragScale, 0.0f);
        const Matrix worldRotation = WithoutTranslation(objectWorld);
        const Matrix inverseWorldRotation = worldRotation.Inverse();
        // 骨の今のフレームの行列: 置いた骨はその行列。関節でない骨で、関節の祖先をもう置いたなら、その祖先に Evaluate の後の相対の姿勢で付いて行った行列
        const auto currentModel = [&](std::uint32_t bone) -> Matrix {
            if (m_isUpdated[bone]) {
                return m_updatedModels[bone];
            }
            const std::int32_t ancestor = m_jointAncestors[bone];
            if (ancestor >= 0 && m_isUpdated[static_cast<std::size_t>(ancestor)]) {
                const auto ancestorBone = static_cast<std::uint32_t>(ancestor);
                return pose.GetModelMatrix(bone) * pose.GetModelMatrix(ancestorBone).Inverse() * m_updatedModels[ancestorBone];
            }
            return pose.GetModelMatrix(bone);
        };

        for (std::size_t i = 0; i < joints.size(); ++i) {
            const ModelSpringJoint& joint = joints[i];
            const ModelSpringChain& chain = springs.GetChains()[joint.m_chain];
            const std::uint32_t bone = joint.m_bone;
            const std::int32_t parent = bones[bone].m_parentIndex;
            // 頭: 骨の親からのずれ（Evaluate の後の行列から）を、このフレームに置き直した親の行列で写す
            const Matrix& oldModel = pose.GetModelMatrix(bone);
            const Matrix parentOld = parent >= 0 ? pose.GetModelMatrix(static_cast<std::uint32_t>(parent)) : Matrix::Identity();
            const Matrix parentNew = parent >= 0 ? currentModel(static_cast<std::uint32_t>(parent)) : Matrix::Identity();
            const Vector3 localPosition = parentOld.Inverse().TransformPoint(GetTranslation(oldModel));
            const Vector3 headModel = parentNew.TransformPoint(localPosition);
            const Vector3 headWorld = objectWorld.TransformPoint(headModel);
            // 元の向き: 骨の休みのローカルの回転 × 親の回転 × 物の回転（行ベクトルの順）
            const Matrix baseWorld = Matrix::Rotation(bones[bone].m_restRotation) * WithoutTranslation(parentNew) * worldRotation;
            const Vector3 restDirection = NormalizeOr(baseWorld.TransformDirection(joint.m_tailOffset), Vector3(0.0f, 1.0f, 0.0f));
            // center の骨のある鎖は、尾をその骨の空間で持つ
            const bool hasCenter = chain.m_centerBone >= 0;
            const Matrix centerWorld = hasCenter ? currentModel(static_cast<std::uint32_t>(chain.m_centerBone)) * objectWorld : Matrix::Identity();
            const Matrix inverseCenterWorld = hasCenter ? centerWorld.Inverse() : Matrix::Identity();
            JointState& state = m_joints[i];
            const bool isTeleported = m_isInitialized && (headWorld - m_worldHeads[i]).LengthSquared() > kTeleportDistance * kTeleportDistance;
            if (!m_isInitialized || isTeleported) {
                // 置き直す: 休みの向きの尾（揺れを捨てる）
                const Vector3 tailWorld = headWorld + baseWorld.TransformDirection(joint.m_tailOffset);
                state.m_length = (tailWorld - headWorld).Length();
                state.m_currentTail = hasCenter ? inverseCenterWorld.TransformPoint(tailWorld) : tailWorld;
                state.m_previousTail = state.m_currentTail;
            }
            Vector3 current = hasCenter ? centerWorld.TransformPoint(state.m_currentTail) : state.m_currentTail;
            Vector3 previous = hasCenter ? centerWorld.TransformPoint(state.m_previousTail) : state.m_previousTail;
            const float stiffness = joint.m_stiffness * stiffnessScale;
            const float keep = 1.0f - std::clamp(joint.m_dragForce * dragScale, 0.0f, 1.0f);
            const Vector3 gravity = joint.m_gravityDirection * (joint.m_gravityPower * gravityScale);
            // 当たりのワールドの形（この関節の刻みの間は変わらない。当たりの骨の行列は、この関節の時の今のフレームの行列）
            m_colliderShapes.clear();
            for (const std::uint32_t colliderIndex : springs.GetChainColliders(joint.m_chain)) {
                const ModelSpringCollider& collider = springs.GetColliders()[colliderIndex];
                const Matrix colliderWorld = currentModel(collider.m_bone) * objectWorld;
                ColliderShape& shape = m_colliderShapes.emplace_back();
                shape.m_start = colliderWorld.TransformPoint(collider.m_offset);
                shape.m_end = collider.m_isCapsule ? colliderWorld.TransformPoint(collider.m_tail) : shape.m_start;
                shape.m_radius = collider.m_radius;
                shape.m_isCapsule = collider.m_isCapsule;
            }
            for (int step = 0; step < stepCount; ++step) {
                // 惰性 + 元の向きへ戻す力 + 重力 → 骨の長さに戻す → 当たりから押し出す（押し出した後も長さに戻す）
                Vector3 next = current + (current - previous) * keep + restDirection * (stiffness * stepSeconds) + gravity * stepSeconds;
                next = headWorld + NormalizeOr(next - headWorld, restDirection) * state.m_length;
                for (const ColliderShape& shape : m_colliderShapes) {
                    // カプセルは、始めの端から終わりの端の線分の、尾に最も近い点を中心にする（両端の外は端の球）
                    Vector3 colliderCenter = shape.m_start;
                    if (shape.m_isCapsule) {
                        const Vector3 segment = shape.m_end - shape.m_start;
                        const float segmentLengthSquared = segment.LengthSquared();
                        if (segmentLengthSquared > 1.0e-12f) {
                            colliderCenter = shape.m_start + segment * std::clamp((next - shape.m_start).Dot(segment) / segmentLengthSquared, 0.0f, 1.0f);
                        }
                    }
                    const float radius = joint.m_hitRadius + shape.m_radius;
                    const Vector3 away = next - colliderCenter;
                    if (away.LengthSquared() < radius * radius) {
                        next = colliderCenter + NormalizeOr(away, restDirection) * radius;
                        next = headWorld + NormalizeOr(next - headWorld, restDirection) * state.m_length;
                    }
                }
                previous = current;
                current = next;
            }
            state.m_currentTail = hasCenter ? inverseCenterWorld.TransformPoint(current) : current;
            state.m_previousTail = hasCenter ? inverseCenterWorld.TransformPoint(previous) : previous;
            // 骨を尾へ向ける（元の向きから、尾への向きへの最短の回転を、ワールドで足す）
            const Vector3 direction = NormalizeOr(current - headWorld, restDirection);
            const Matrix rotationModel = baseWorld * Matrix::Rotation(Quaternion::FromTo(restDirection, direction)) * inverseWorldRotation;
            const Matrix newModel = WithTranslation(rotationModel, headModel);
            m_updatedModels[bone] = newModel;
            m_isUpdated[bone] = true;
            m_worldHeads[i] = headWorld;
            m_worldTails[i] = current;
        }
        // 関節でない骨で、関節の祖先を置いた物も、その祖先に付いて行った行列を置く（VRM 1.0 の尾のノードのスキンが、揺れに付いて行く。9m8b）
        for (std::size_t bone = 0; bone < m_jointAncestors.size(); ++bone) {
            const std::int32_t ancestor = m_jointAncestors[bone];
            if (ancestor >= 0 && m_isUpdated[static_cast<std::size_t>(ancestor)] && !m_isUpdated[bone]) {
                const auto ancestorBone = static_cast<std::uint32_t>(ancestor);
                m_updatedModels[bone] = pose.GetModelMatrix(static_cast<std::uint32_t>(bone)) * pose.GetModelMatrix(ancestorBone).Inverse() * m_updatedModels[ancestorBone];
                m_isUpdated[bone] = true;
            }
        }
        // ポーズに置くのは、全部の関節の後にまとめる（ループの中で置くと、後の子の関節が、置き直した親の行列を Evaluate の親の行列として読み、
        // 子の頭が親の揺れについて行かない。ループの中の親の新しい行列は m_updatedModels から読む。単位 ② のレビューの C1）
        for (std::size_t bone = 0; bone < m_isUpdated.size(); ++bone) {
            if (m_isUpdated[bone]) {
                pose.SetModelMatrix(static_cast<std::uint32_t>(bone), m_updatedModels[bone]);
            }
        }
        m_isInitialized = true;
    }
} // namespace Engine
