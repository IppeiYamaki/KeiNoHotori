#include "Engine/Graphics/Animation/ModelSpringBones.h"

#include <utility>

#include "Engine/Utility/Assert.h"

namespace Engine {
    ModelSpringBones::ModelSpringBones(std::vector<ModelSpringJoint> joints, std::vector<ModelSpringCollider> colliders, std::vector<ModelSpringChain> chains,
        std::vector<std::uint32_t> chainColliders, std::uint32_t boneCount)
        : m_joints(std::move(joints)), m_colliders(std::move(colliders)), m_chains(std::move(chains)), m_chainColliders(std::move(chainColliders)), m_boneCount(boneCount) {
#if ENGINE_ASSERT_ENABLED
        for (std::size_t i = 0; i < m_joints.size(); ++i) {
            const ModelSpringJoint& joint = m_joints[i];
            ENGINE_ASSERT(joint.m_bone < m_boneCount, "A spring joint points to a bone outside the skeleton.");
            ENGINE_ASSERT(joint.m_parentJoint < static_cast<std::int32_t>(i), "A spring joint must come after its parent joint.");
            ENGINE_ASSERT(joint.m_chain < m_chains.size(), "A spring joint points to a chain outside the table.");
        }
        for (const ModelSpringCollider& collider : m_colliders) {
            ENGINE_ASSERT(collider.m_bone < m_boneCount, "A spring collider points to a bone outside the skeleton.");
        }
        for (const ModelSpringChain& chain : m_chains) {
            ENGINE_ASSERT(chain.m_jointCount > 0 && chain.m_firstJoint + chain.m_jointCount <= m_joints.size(), "A spring chain has a joint range outside the table.");
            ENGINE_ASSERT(chain.m_firstCollider + chain.m_colliderCount <= m_chainColliders.size(), "A spring chain has a collider range outside the table.");
            ENGINE_ASSERT(chain.m_centerBone < static_cast<std::int32_t>(m_boneCount), "A spring chain has a center bone outside the skeleton.");
        }
        for (const std::uint32_t collider : m_chainColliders) {
            ENGINE_ASSERT(collider < m_colliders.size(), "A spring chain points to a collider outside the table.");
        }
#endif
    }

    std::span<const std::uint32_t> ModelSpringBones::GetChainColliders(std::uint32_t chain) const {
        const bool isInRange = chain < m_chains.size();
        ENGINE_ASSERT(isInRange, "The spring chain index is out of range.");
        if (!isInRange) {
            return {};
        }
        const ModelSpringChain& entry = m_chains[chain];
        return std::span<const std::uint32_t>(m_chainColliders).subspan(entry.m_firstCollider, entry.m_colliderCount);
    }
} // namespace Engine
