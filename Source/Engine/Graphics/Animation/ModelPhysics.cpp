#include "Engine/Graphics/Animation/ModelPhysics.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>

#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 物理で動く剛体（演算が Physics か PhysicsWithBonePosition）か。
        [[nodiscard]] constexpr bool IsDynamicMode(ModelRigidBodyMode mode) { return mode == ModelRigidBodyMode::Physics || mode == ModelRigidBodyMode::PhysicsWithBonePosition; }
    } // namespace

    ModelPhysics::ModelPhysics(std::vector<ModelRigidBody> rigidBodies, std::vector<ModelPhysicsJoint> joints, const ModelSkeleton& skeleton)
        : m_rigidBodies(std::move(rigidBodies))
        , m_joints(std::move(joints))
        , m_boneCount(static_cast<std::uint32_t>(skeleton.GetBones().size())) {
        ENGINE_ASSERT(!m_rigidBodies.empty() && m_rigidBodies.size() <= static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()),
            "A physics table needs 1 to 2^31 - 1 rigid bodies.");
        ENGINE_ASSERT(std::ranges::all_of(m_rigidBodies,
                          [boneCount = static_cast<std::int64_t>(skeleton.GetBones().size())](const ModelRigidBody& body) {
                              // -1 は無し。ほかは骨の表の中。物理で動く剛体は質量を持つ
                              return body.m_boneIndex >= -1 && body.m_boneIndex < boneCount && body.m_group < kRigidBodyGroupCount &&
                                  (!IsDynamicMode(body.m_mode) || body.m_mass > 0.0f);
                          }),
            "A rigid body has a bone index or group out of range, or moves by physics without mass.");
        ENGINE_ASSERT(std::ranges::all_of(m_joints,
                          [this](const ModelPhysicsJoint& joint) {
                              return joint.m_bodyA < m_rigidBodies.size() && joint.m_bodyB < m_rigidBodies.size() && joint.m_bodyA != joint.m_bodyB;
                          }),
            "A joint names a rigid body out of range or joins a rigid body to itself.");

        // 骨ごとの、骨を動かす剛体（同じ骨に付く、物理で動く剛体のうち、番号のいちばん小さいもの。骨が -1 の剛体は骨を動かさない）
        m_drivingBodies.assign(m_boneCount, -1);
        for (std::size_t i = 0; i < m_rigidBodies.size(); ++i) {
            const ModelRigidBody& body = m_rigidBodies[i];
            if (!IsDynamicMode(body.m_mode) || body.m_boneIndex < 0 || static_cast<std::uint32_t>(body.m_boneIndex) >= m_boneCount) {
                continue;
            }
            std::int32_t& drivingBody = m_drivingBodies[static_cast<std::size_t>(body.m_boneIndex)];
            if (drivingBody < 0) {
                drivingBody = static_cast<std::int32_t>(i);
            }
        }

        // 物理の後に計算し直す骨: 骨を動かす剛体がある骨と、親か回転の付与の元が計算し直す骨である骨（計算の順に 1 回たどるので、子孫と付与の先が続けて入る）
        const std::span<const ModelBone> bones = skeleton.GetBones();
        std::vector<bool> isRefreshed(m_boneCount, false);
        for (const std::uint32_t boneIndex : skeleton.GetEvaluationOrder()) {
            const ModelBone& bone = bones[boneIndex];
            const bool isDriven = m_drivingBodies[boneIndex] >= 0;
            const bool isParentRefreshed = bone.m_parentIndex >= 0 && isRefreshed[static_cast<std::size_t>(bone.m_parentIndex)];
            const bool isInheritSourceRefreshed = bone.m_isInheritRotation && bone.m_inheritSourceIndex >= 0 && isRefreshed[static_cast<std::size_t>(bone.m_inheritSourceIndex)];
            if (isDriven || isParentRefreshed || isInheritSourceRefreshed) {
                isRefreshed[boneIndex] = true;
                m_refreshOrder.push_back(boneIndex);
            }
        }
    }

    std::optional<std::uint32_t> ModelPhysics::TryGetDrivingBody(std::uint32_t boneIndex) const {
        if (boneIndex >= m_drivingBodies.size() || m_drivingBodies[boneIndex] < 0) {
            return std::nullopt;
        }
        return static_cast<std::uint32_t>(m_drivingBodies[boneIndex]);
    }
} // namespace Engine
