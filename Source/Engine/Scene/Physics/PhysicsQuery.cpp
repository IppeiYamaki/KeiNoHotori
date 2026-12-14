#include "Engine/Scene/Physics/PhysicsQuery.h"

#include <algorithm>
#include <cmath>

#include "Engine/Scene/Components/Collider.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Physics/CollisionContact.h"
#include "Engine/Scene/Physics/PhysicsSystem.h"
#include "Engine/Scene/Physics/ShapeRaycast.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"

namespace Engine {
    namespace {
        [[nodiscard]] bool IsPositiveFinite(float value) { return std::isfinite(value) && value > 0.0f; }

        /// @brief object が excluded か、その子孫か（excluded が nullptr なら false）。
        [[nodiscard]] bool IsExcluded(const GameObject& object, const GameObject* excluded) {
            if (excluded == nullptr) {
                return false;
            }
            for (const Transform* transform = &object.GetTransform(); transform != nullptr; transform = transform->FindParent()) {
                if (&transform->GetGameObject() == excluded) {
                    return true;
                }
            }
            return false;
        }

        /// @brief collider が問い合わせの相手か（物理の対象で、Trigger と除く物の絞り込みに掛からない）。
        [[nodiscard]] bool IsQueryTarget(const Collider& collider, const PhysicsQueryFilter& filter, const GameObject* excluded) {
            if (!PhysicsSystem::IsInPhysics(collider)) {
                return false;
            }
            if (collider.IsTrigger() && !filter.m_shouldHitTriggers) {
                return false;
            }
            return !IsExcluded(collider.GetGameObject(), excluded);
        }

        /// @brief 囲む球（bounds）で、レイが届かない物を先に外せるか。
        /// @note  外すのは、レイの直線が球に届かない、球が全部後ろ、球が maxDistance より遠い、の 3 つだけ。始点が球の中にある物は外さない
        ///        （TryRaycastShape の「中なら当てない」を囲む球に流用すると、扁平な床の上や箱の角の近くから撃った組を落とす）。
        [[nodiscard]] bool CanSkipByBoundingSphere(const Ray& ray, const CollisionShape& bounds, float maxDistance) {
            const Vector3 toCenter = bounds.m_center - ray.GetOrigin();
            const float along = toCenter.Dot(ray.GetDirection());
            const float radius = bounds.m_radius;
            if (toCenter.LengthSquared() - along * along > radius * radius) {
                return true; // 直線が球に届かない
            }
            if (along + radius < 0.0f) {
                return true; // 球が全部後ろ
            }
            return along - radius > maxDistance; // 届く距離より遠い
        }
    } // namespace

    std::optional<RaycastHit> TryRaycast(const Scene& scene, const Ray& ray, float maxDistance, const PhysicsQueryFilter& filter) {
        const bool isDistanceValid = maxDistance >= 0.0f; // NaN は false になる。+inf は通す
        ENGINE_ASSERT(isDistanceValid, "maxDistance must be 0 or more (NaN is not allowed).");
        if (!isDistanceValid || !ray.IsValid()) {
            return std::nullopt;
        }
        const GameObject* excluded = scene.Resolve(filter.m_excluded);
        std::optional<RaycastHit> best;
        float bestDistance = maxDistance; // 今の最も近い距離。これより遠い物は調べない
        for (const Collider* collider : scene.GetComponents<Collider>()) {
            if (!IsQueryTarget(*collider, filter, excluded)) {
                continue;
            }
            const CollisionShape shape = collider->BuildWorldShape();
            if (CanSkipByBoundingSphere(ray, GetBoundingSphere(shape), bestDistance)) {
                continue;
            }
            const std::optional<ShapeRaycastHit> hit = TryRaycastShape(ray, shape, bestDistance);
            if (!hit.has_value() || (best.has_value() && hit->m_distance >= best->m_distance)) {
                continue; // 同じ距離なら、登録簿で先の物を残す
            }
            best = RaycastHit{ hit->m_point, hit->m_normal, hit->m_distance, collider, collider->GetGameObject().GetHandle() };
            bestDistance = hit->m_distance;
        }
        return best;
    }

    std::vector<const Collider*> OverlapShape(const Scene& scene, const CollisionShape& shape, const PhysicsQueryFilter& filter) {
        std::vector<const Collider*> result;
        const GameObject* excluded = scene.Resolve(filter.m_excluded);
        const CollisionShape queryBounds = GetBoundingSphere(shape);
        for (const Collider* collider : scene.GetComponents<Collider>()) {
            if (!IsQueryTarget(*collider, filter, excluded)) {
                continue;
            }
            const CollisionShape colliderShape = collider->BuildWorldShape();
            const CollisionShape bounds = GetBoundingSphere(colliderShape);
            const float radiusSum = queryBounds.m_radius + bounds.m_radius;
            if ((queryBounds.m_center - bounds.m_center).LengthSquared() >= radiusSum * radiusSum) {
                continue; // 囲む球が離れているか、接しているだけ（物理の組の選び方と同じ）
            }
            if (TryGetContact(shape, colliderShape).has_value()) {
                result.push_back(collider);
            }
        }
        return result;
    }

    std::vector<const Collider*> OverlapSphere(const Scene& scene, const Vector3& center, float radius, const PhysicsQueryFilter& filter) {
        const bool isValid = IsFinite(center) && IsPositiveFinite(radius);
        ENGINE_ASSERT(isValid, "OverlapSphere center must be finite and radius must be positive and finite.");
        if (!isValid) {
            return {};
        }
        return OverlapShape(scene, CollisionShape::FromSphere(center, radius), filter);
    }

    std::vector<const Collider*> OverlapBox(const Scene& scene, const Vector3& center, const Quaternion& rotation, const Vector3& halfExtents, const PhysicsQueryFilter& filter) {
        // 回転は FromBox と同じ形で確かめる（成分ごとに有限で、一番大きい成分が 0 でない。成分の 2 乗の和は、とても大きい・小さい有限の回転で
        // float の範囲を外れるので使わない）
        const bool isRotationFinite = std::isfinite(rotation.x) && std::isfinite(rotation.y) && std::isfinite(rotation.z) && std::isfinite(rotation.w);
        const float largestRotation = std::max({ std::fabs(rotation.x), std::fabs(rotation.y), std::fabs(rotation.z), std::fabs(rotation.w) });
        const bool isValid = IsFinite(center) && IsPositiveFinite(halfExtents.x) && IsPositiveFinite(halfExtents.y) && IsPositiveFinite(halfExtents.z) &&
            isRotationFinite && largestRotation > 0.0f;
        ENGINE_ASSERT(isValid, "OverlapBox center must be finite, halfExtents must be positive and finite, and rotation must be a finite non-zero quaternion.");
        if (!isValid) {
            return {}; // FromBox に渡す前に確かめるので、FromBox のアサートは重ねて出ない
        }
        return OverlapShape(scene, CollisionShape::FromBox(center, rotation, halfExtents), filter);
    }

    std::vector<const Collider*> OverlapCapsule(const Scene& scene, const Vector3& segmentStart, const Vector3& segmentEnd, float radius, const PhysicsQueryFilter& filter) {
        const bool isValid = IsFinite(segmentStart) && IsFinite(segmentEnd) && IsPositiveFinite(radius);
        ENGINE_ASSERT(isValid, "OverlapCapsule segment must be finite and radius must be positive and finite.");
        if (!isValid) {
            return {};
        }
        return OverlapShape(scene, CollisionShape::FromCapsule(segmentStart, segmentEnd, radius), filter);
    }
} // namespace Engine
