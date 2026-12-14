#include "Engine/Scene/Physics/PhysicsSystem.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Components/Collider.h"
#include "Engine/Scene/Components/Rigidbody.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/Physics/BodyMassProperties.h"
#include "Engine/Scene/Physics/CollisionContact.h"
#include "Engine/Scene/Physics/CollisionInfo.h"
#include "Engine/Scene/Physics/CollisionShape.h"
#include "Engine/Scene/Physics/ContactManifold.h"
#include "Engine/Scene/Physics/ContactSolver.h"
#include "Engine/Scene/Physics/ContactTable.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Quaternion.h"

namespace Engine {
    namespace {
        /// @brief 眠る速さ（これより遅い状態が続くと眠る。メートル毎秒）。
        constexpr float kSleepLinearSpeed = 0.05f;

        /// @brief 眠る角速度（ラジアン毎秒。約 3 度毎秒）。
        constexpr float kSleepAngularSpeed = 0.05f;

        /// @brief 前の固定ステップの接点と同じとみなす距離（メートル。温めた始めに使う）。
        constexpr float kWarmStartDistance = 0.02f;

        /// @brief 眠った物を起こすめり込み（許すめり込みに対する倍数。眠った物に静的な Collider を押し込んだときなど）。
        constexpr float kWakePenetrationRatio = 4.0f;

        /// @brief 眠った物を起こす、Kinematic の物の速さ（メートル毎秒、ラジアン毎秒）。
        constexpr float kWakeKinematicSpeed = 1.0e-4f;

        /// @brief 角速度を 0 とみなす値（ラジアン毎秒。回転を作らない）。
        constexpr float kMinAngularSpeed = 1.0e-9f;

        /// @brief 跳ね返る、近づく速さの下限（メートル毎秒）。
        constexpr float kRestitutionThreshold = 1.0f;

        /// @brief 接触の組に起きたこと。
        enum class ContactEvent : std::uint8_t {
            Enter, ///< 始まった
            Stay,  ///< 前の固定ステップから続いている（Trigger の組も含む）
            Exit,  ///< 終わった
        };

        /// @brief この固定ステップで物理の対象の Rigidbody 1 つ分の状態。
        struct BodyState final {
            Rigidbody* m_body = nullptr;
            Transform* m_transform = nullptr;
            Vector3 m_startPosition;           ///< 固定ステップの始めのワールドの位置
            Quaternion m_startRotation;        ///< 固定ステップの始めのワールドの回転
            Vector3 m_centerOfMass;            ///< 固定ステップの始めの重心（ワールド）
            Vector3 m_localCenterOfMass;       ///< 重心の、位置からの差を、回転の前の向きにしたもの
            Matrix3x3 m_inverseInertia;        ///< 慣性の逆（ワールド。止めた軸は 0）
            float m_inverseMass = 0.0f;
            Vector3 m_velocity;                ///< 速度（解く前。Kinematic は位置の変わりから出した速度）
            Vector3 m_angularVelocity;         ///< 角速度（解く前。Kinematic は回転の変わりから出した角速度）
            Vector3 m_tentativeVelocity;       ///< 接触を調べる形を作るのに使った速度
            Vector3 m_tentativeAngularVelocity;
            std::vector<CollisionShape> m_massShapes; ///< 慣性を作る形（Trigger でない Collider の、始めの形）
            bool m_isDynamic = false;          ///< 物理で動かす（Kinematic でなく、位置を設定できる）
            bool m_isAwake = false;            ///< 物理で動かす物のうち、起きていて、この固定ステップで進める
        };

        /// @brief この固定ステップで調べる Collider 1 つ分の情報。
        struct ColliderState final {
            GameObject* m_gameObject = nullptr;
            const Collider* m_collider = nullptr;
            CollisionShape m_shape;  ///< 接触を調べる形（物理で動かす物は、解く前の速度で進めた形）
            CollisionShape m_bounds; ///< m_shape を囲む球
            std::uint32_t m_id = 0;
            int m_bodyIndex = -1;    ///< 物理の対象の Rigidbody の番号（BodyState の番号。-1 は静的な Collider）
            bool m_isTrigger = false;
            bool m_isStatic = false; ///< 静的な Collider か（同じ GameObject に物理の対象の Rigidbody が無い）
            bool m_hasChangedValues = false; ///< 前の固定ステップから、形や摩擦などの値が変わったか（静的な物なら、触れている物を起こす）
        };

        /// @brief この固定ステップで見つかった接触 1 つ分。
        struct FoundContact final {
            ContactTable::Record m_record;
            std::optional<ContactManifold> m_manifold; ///< 解く組だけ
            int m_firstBody = -1;
            int m_secondBody = -1;
            float m_friction = 0.0f;
            float m_restitution = 0.0f;
            float m_rollingFriction = 0.0f;
            bool m_hasStaticCollider = false;
        };

        /// @brief gameObject か、その祖先のどれかが破棄の予約をされているか（予約されたものの子孫は、区切りで一緒に破棄される）。
        [[nodiscard]] bool IsPendingDestroyInHierarchy(const GameObject& gameObject) {
            for (const Transform* transform = &gameObject.GetTransform(); transform != nullptr; transform = transform->FindParent()) {
                if (transform->GetGameObject().IsPendingDestroy()) {
                    return true;
                }
            }
            return false;
        }

        /// @brief ancestor が descendant の祖先か（自分自身は含まない）。
        [[nodiscard]] bool IsAncestorOf(const GameObject& ancestor, const GameObject& descendant) {
            for (const Transform* transform = descendant.GetTransform().FindParent(); transform != nullptr; transform = transform->FindParent()) {
                if (&transform->GetGameObject() == &ancestor) {
                    return true;
                }
            }
            return false;
        }

        /// @brief velocity の長さを maxLength 以下にする（向きは保つ。有限でなければ 0）。
        [[nodiscard]] Vector3 ClampLength(const Vector3& velocity, float maxLength) {
            if (velocity.LengthSquared() <= maxLength * maxLength) {
                return velocity;
            }
            // 一番大きい成分で割ってから向きを求める（成分が大きいと、そのまま 2 乗したときに float の範囲を超えるため）。
            // 有限かは成分ごとに確かめる（NaN があると、std::max の結果は並び順で変わり、NaN を拾わないことがあるため）
            if (!IsFinite(velocity)) {
                return Vector3::Zero();
            }
            const float largest = std::max({ std::fabs(velocity.x), std::fabs(velocity.y), std::fabs(velocity.z) });
            return (velocity / largest).Normalized() * maxLength;
        }

        /// @brief 角速度 angularVelocity で time 秒回る回転（ワールドの向き）。
        [[nodiscard]] Quaternion GetRotationDelta(const Vector3& angularVelocity, float time) {
            const float speed = angularVelocity.Length();
            if (!(speed > kMinAngularSpeed) || !std::isfinite(speed)) {
                return Quaternion::Identity();
            }
            return Quaternion::FromAxisAngle(angularVelocity / speed, speed * time);
        }

        /// @brief from から to への回転（ワールド。from の後に掛けると to になる）を、time 秒で回る角速度にする（短い向きの回り）。
        [[nodiscard]] Vector3 GetAngularVelocityBetween(const Quaternion& from, const Quaternion& to, float time) {
            Quaternion delta = (from.Inverse() * to).Normalized();
            if (delta.w < 0.0f) {
                delta = Quaternion(-delta.x, -delta.y, -delta.z, -delta.w);
            }
            const Vector3 axis(delta.x, delta.y, delta.z);
            const float sinHalf = axis.Length();
            if (!(sinHalf > 1.0e-7f) || !std::isfinite(sinHalf)) {
                return Vector3::Zero();
            }
            const float angle = 2.0f * std::atan2(sinHalf, delta.w);
            return axis / sinHalf * (angle / time);
        }

        /// @brief 形を、点 pivotFrom のまわりに rotation で回し、pivotFrom を pivotTo へ動かす。
        [[nodiscard]] CollisionShape MoveShape(const CollisionShape& shape, const Vector3& pivotFrom, const Vector3& pivotTo, const Quaternion& rotation) {
            CollisionShape moved = shape;
            const auto movePoint = [&](const Vector3& point) { return pivotTo + rotation.Rotate(point - pivotFrom); };
            moved.m_center = movePoint(shape.m_center);
            moved.m_segmentStart = movePoint(shape.m_segmentStart);
            moved.m_segmentEnd = movePoint(shape.m_segmentEnd);
            if (shape.m_type == CollisionShapeType::Box) {
                moved.m_axisX = rotation.Rotate(shape.m_axisX).Normalized();
                moved.m_axisY = rotation.Rotate(shape.m_axisY).Normalized();
                moved.m_axisZ = rotation.Rotate(shape.m_axisZ).Normalized();
            }
            return moved;
        }

        /// @brief 互いに素な集まり（眠りの島）。
        class DisjointSet final {
        public:
            explicit DisjointSet(std::size_t count) : m_parents(count) { std::iota(m_parents.begin(), m_parents.end(), std::size_t { 0 }); }

            [[nodiscard]] std::size_t Find(std::size_t index) {
                while (m_parents[index] != index) {
                    m_parents[index] = m_parents[m_parents[index]];
                    index = m_parents[index];
                }
                return index;
            }

            void Unite(std::size_t lhs, std::size_t rhs) {
                const std::size_t rootLhs = Find(lhs);
                const std::size_t rootRhs = Find(rhs);
                if (rootLhs != rootRhs) {
                    m_parents[std::max(rootLhs, rootRhs)] = std::min(rootLhs, rootRhs);
                }
            }

        private:
            std::vector<std::size_t> m_parents;
        };
    } // namespace

    void PhysicsSystem::Step(Scene& scene, float fixedDeltaTime) const {
        ENGINE_ASSERT(fixedDeltaTime > 0.0f, "fixedDeltaTime must be positive.");
        if (!(fixedDeltaTime > 0.0f)) {
            return;
        }
        ContactTable& table = scene.m_contacts;
        const std::uint64_t step = table.AdvanceStep();
        // 重力を変えたら、眠った物を全部起こす
        const bool hasGravityChanged = table.UpdateGravity(m_gravity);

        // 1. 物理の対象の Rigidbody の状態を集める
        std::vector<BodyState> bodies;
        std::unordered_map<const Rigidbody*, int> bodyIndices;
        for (Rigidbody* body : scene.GetComponents<Rigidbody>()) {
            if (!IsInPhysics(*body)) {
                // 物理から外れている間の動きは、戻ったときに速さにしない（無効にして動かし、有効に戻した Kinematic の物が、載った物を飛ばさない）
                body->m_hasLastPose = false;
                continue;
            }
            BodyState state;
            state.m_body = body;
            state.m_transform = &body->GetTransform();
            state.m_startPosition = state.m_transform->GetWorldPosition();
            state.m_startRotation = state.m_transform->GetWorldRotation();
            state.m_isDynamic = !body->IsKinematic() && state.m_transform->CanSetWorldPosition();
            const bool hasMovedByCode = body->m_hasLastPose &&
                (body->m_lastPosition != state.m_startPosition || body->m_lastRotation != state.m_startRotation);
            if (state.m_isDynamic) {
                // コードで動かされた物、重力が変わった物、眠らせない物は起こす
                if (hasMovedByCode || hasGravityChanged || !body->m_isSleepEnabled) {
                    body->WakeUp();
                }
                state.m_isAwake = !body->m_isSleeping;
            }
            else if (body->IsKinematic() && body->m_hasLastPose) {
                // Kinematic の速さは、前の固定ステップからの姿勢の変わり（Teleport の後は、その位置から）
                state.m_velocity = (state.m_startPosition - body->m_lastPosition) / fixedDeltaTime;
                state.m_angularVelocity = GetAngularVelocityBetween(body->m_lastRotation, state.m_startRotation, fixedDeltaTime);
                if (!IsFinite(state.m_velocity) || !IsFinite(state.m_angularVelocity)) {
                    state.m_velocity = Vector3::Zero();
                    state.m_angularVelocity = Vector3::Zero();
                }
            }
            bodyIndices.emplace(body, static_cast<int>(bodies.size()));
            bodies.push_back(std::move(state));
        }

        // 2. 物理の対象の Collider の始めの形を集める（Rigidbody のある物と、静的な物に分ける。静的どうしの組は調べない）
        std::vector<ColliderState> bodyColliders;
        std::vector<ColliderState> staticColliders;
        for (Collider* collider : scene.GetComponents<Collider>()) {
            if (!IsInPhysics(*collider)) {
                continue;
            }
            if (collider->m_contactId == 0) {
                collider->m_contactId = table.IssueColliderId();
            }
            GameObject& gameObject = collider->GetGameObject();
            Rigidbody* body = gameObject.FindComponent<Rigidbody>();
            ColliderState state;
            state.m_gameObject = &gameObject;
            state.m_collider = collider;
            state.m_shape = collider->BuildWorldShape();
            state.m_id = collider->m_contactId;
            state.m_hasChangedValues = collider->m_hasChangedValues;
            collider->m_hasChangedValues = false;
            state.m_isTrigger = collider->IsTrigger();
            const auto found = body != nullptr ? bodyIndices.find(body) : bodyIndices.end();
            if (found != bodyIndices.end()) {
                state.m_bodyIndex = found->second;
                BodyState& owner = bodies[static_cast<std::size_t>(found->second)];
                if (owner.m_isDynamic && !state.m_isTrigger) {
                    owner.m_massShapes.push_back(state.m_shape);
                }
                bodyColliders.push_back(state);
            }
            else {
                state.m_isStatic = true;
                staticColliders.push_back(state);
            }
        }

        // 3. 物理で動かす物の重心と慣性を作り、起きている物に重力と減衰をかける
        for (BodyState& state : bodies) {
            if (!state.m_isDynamic) {
                continue;
            }
            Rigidbody& body = *state.m_body;
            const std::optional<Vector3> customCenter =
                body.m_hasCustomCenterOfMass ? std::optional<Vector3>(state.m_transform->GetWorldMatrix().TransformPoint(body.m_centerOfMass)) : std::nullopt;
            const BodyMassProperties mass = ComputeMassProperties(state.m_massShapes, body.GetMass(), state.m_startPosition, customCenter);
            state.m_centerOfMass = mass.m_centerOfMass;
            state.m_localCenterOfMass = state.m_startRotation.Inverse().Rotate(mass.m_centerOfMass - state.m_startPosition);
            state.m_inverseMass = 1.0f / body.GetMass();
            state.m_inverseInertia = InvertSymmetric(mass.m_inertia);
            for (int axis = 0; axis < 3; ++axis) {
                if (body.m_isRotationFrozen[axis]) {
                    state.m_inverseInertia = ZeroAxis(state.m_inverseInertia, axis);
                }
            }
            if (!state.m_isAwake) {
                continue;
            }
            Vector3 velocity = body.m_velocity;
            if (body.IsGravityEnabled()) {
                velocity += m_gravity * fixedDeltaTime;
            }
            // 減衰は 1 / (1 + 減衰 × 間隔) を掛ける（間隔や減衰が大きくても、速度の向きが反転しない）
            velocity *= 1.0f / (1.0f + body.GetLinearDamping() * fixedDeltaTime);
            Vector3 angularVelocity = body.m_angularVelocity * (1.0f / (1.0f + body.GetAngularDamping() * fixedDeltaTime));
            if (body.m_isRotationFrozen[0]) {
                angularVelocity.x = 0.0f;
            }
            if (body.m_isRotationFrozen[1]) {
                angularVelocity.y = 0.0f;
            }
            if (body.m_isRotationFrozen[2]) {
                angularVelocity.z = 0.0f;
            }
            state.m_velocity = ClampLength(velocity, m_maxSpeed);
            state.m_angularVelocity = ClampLength(angularVelocity, m_maxAngularSpeed);
            state.m_tentativeVelocity = state.m_velocity;
            state.m_tentativeAngularVelocity = state.m_angularVelocity;
        }

        // 4. 接触を調べる形: 起きている物は、解く前の速度で 1 固定ステップ進めた形にする（その形で重なれば、この固定ステップで当たる）。
        //    眠っている物は、起きているときと同じく、重力で 1 固定ステップ進めた形にする（止まった物は、押し戻した後のめり込みが 0 に近く、
        //    動かさずに調べると、接しているだけになって接触が途切れるため）
        const auto moveToTentative = [&bodies, fixedDeltaTime, this](ColliderState& state) {
            if (state.m_bodyIndex >= 0) {
                const BodyState& body = bodies[static_cast<std::size_t>(state.m_bodyIndex)];
                if (body.m_isAwake) {
                    state.m_shape = MoveShape(state.m_shape, body.m_centerOfMass, body.m_centerOfMass + body.m_tentativeVelocity * fixedDeltaTime,
                        GetRotationDelta(body.m_tentativeAngularVelocity, fixedDeltaTime));
                }
                else if (body.m_isDynamic && body.m_body->IsGravityEnabled()) {
                    const Vector3 fall = m_gravity * (fixedDeltaTime * fixedDeltaTime);
                    state.m_shape = MoveShape(state.m_shape, body.m_centerOfMass, body.m_centerOfMass + fall, Quaternion::Identity());
                }
            }
            state.m_bounds = GetBoundingSphere(state.m_shape);
        };
        for (ColliderState& state : bodyColliders) {
            moveToTentative(state);
        }
        for (ColliderState& state : staticColliders) {
            moveToTentative(state);
        }

        // 5. 組を調べる（囲む球が重なり、同じ GameObject どうしでも、祖先と子孫の関係でもない組）。
        //    少なくとも一方が物理で動かす物で、どちらも Trigger でない組は、接点の組も求める
        std::vector<FoundContact> founds;
        const auto isDynamic = [&bodies](int index) { return index >= 0 && bodies[static_cast<std::size_t>(index)].m_isDynamic; };
        const auto testPair = [&](const ColliderState& lhs, const ColliderState& rhs) {
            const Vector3 offset = lhs.m_bounds.m_center - rhs.m_bounds.m_center;
            const float reach = lhs.m_bounds.m_radius + rhs.m_bounds.m_radius;
            if (!(offset.LengthSquared() < reach * reach)) {
                return;
            }
            if (lhs.m_gameObject == rhs.m_gameObject || IsAncestorOf(*lhs.m_gameObject, *rhs.m_gameObject) ||
                IsAncestorOf(*rhs.m_gameObject, *lhs.m_gameObject)) {
                return;
            }
            // 表の中では、番号が小さい Collider を first にする（法線は second から first へ向く）
            const ColliderState& first = lhs.m_id < rhs.m_id ? lhs : rhs;
            const ColliderState& second = lhs.m_id < rhs.m_id ? rhs : lhs;
            const bool isTrigger = first.m_isTrigger || second.m_isTrigger;
            const bool isSolved = !isTrigger && (isDynamic(first.m_bodyIndex) || isDynamic(second.m_bodyIndex));
            FoundContact found;
            if (isSolved) {
                found.m_manifold = TryGetContactManifold(first.m_shape, second.m_shape);
                if (!found.m_manifold) {
                    return;
                }
                found.m_record.m_contact = found.m_manifold->m_contact;
            }
            else {
                const std::optional<CollisionContact> contact = TryGetContact(first.m_shape, second.m_shape);
                if (!contact) {
                    return;
                }
                found.m_record.m_contact = *contact;
            }
            found.m_record.m_key = ContactTable::MakeKey(first.m_id, second.m_id);
            found.m_record.m_first = first.m_gameObject->GetHandle();
            found.m_record.m_second = second.m_gameObject->GetHandle();
            found.m_record.m_isTrigger = isTrigger;
            found.m_firstBody = first.m_bodyIndex;
            found.m_secondBody = second.m_bodyIndex;
            found.m_hasStaticCollider = first.m_isStatic || second.m_isStatic;
            // 値の変わった静的な Collider に触れている物は起こす（摩擦を下げた坂の上で、眠ったまま止まらないように）
            for (const auto& [changed, other] : { std::pair{ &first, &second }, std::pair{ &second, &first } }) {
                if (changed->m_isStatic && changed->m_hasChangedValues && isDynamic(other->m_bodyIndex)) {
                    bodies[static_cast<std::size_t>(other->m_bodyIndex)].m_body->WakeUp();
                }
            }
            // 摩擦と転がりの抵抗は 2 つの積の平方根、跳ね返りは大きいほう
            found.m_friction = std::sqrt(first.m_collider->GetFriction() * second.m_collider->GetFriction());
            found.m_rollingFriction = std::sqrt(first.m_collider->GetRollingFriction() * second.m_collider->GetRollingFriction());
            found.m_restitution = std::max(first.m_collider->GetBounciness(), second.m_collider->GetBounciness());
            founds.push_back(std::move(found));
        };
        for (std::size_t i = 0; i < bodyColliders.size(); ++i) {
            for (std::size_t j = i + 1; j < bodyColliders.size(); ++j) {
                testPair(bodyColliders[i], bodyColliders[j]);
            }
            for (const ColliderState& staticCollider : staticColliders) {
                testPair(bodyColliders[i], staticCollider);
            }
        }
        // 組の番号の順にする（解く順と、コールバックを呼ぶ順を、見つけた順によらず決める）
        std::sort(founds.begin(), founds.end(), [](const FoundContact& lhs, const FoundContact& rhs) { return lhs.m_record.m_key < rhs.m_record.m_key; });

        // 6. 起こす: 眠った物は、起きた物と触れたら（接触でつながった物ごと）、動いている Kinematic の物に触れたら、深くめり込んだら起きる
        DisjointSet islands(bodies.size());
        const auto isMovingKinematic = [&bodies](int index) {
            if (index < 0) {
                return false;
            }
            const BodyState& body = bodies[static_cast<std::size_t>(index)];
            return !body.m_isDynamic && (body.m_velocity.LengthSquared() > kWakeKinematicSpeed * kWakeKinematicSpeed ||
                                            body.m_angularVelocity.LengthSquared() > kWakeKinematicSpeed * kWakeKinematicSpeed);
        };
        const float wakePenetration = kWakePenetrationRatio * m_allowedPenetration;
        for (const FoundContact& found : founds) {
            if (!found.m_manifold) {
                continue;
            }
            const bool isFirstDynamic = isDynamic(found.m_firstBody);
            const bool isSecondDynamic = isDynamic(found.m_secondBody);
            if (isFirstDynamic && isSecondDynamic) {
                islands.Unite(static_cast<std::size_t>(found.m_firstBody), static_cast<std::size_t>(found.m_secondBody));
            }
            float deepest = 0.0f;
            for (int i = 0; i < found.m_manifold->m_pointCount; ++i) {
                deepest = std::max(deepest, found.m_manifold->m_points[static_cast<std::size_t>(i)].m_penetration);
            }
            const bool shouldWake = deepest > wakePenetration || isMovingKinematic(found.m_firstBody) || isMovingKinematic(found.m_secondBody);
            if (shouldWake) {
                for (const int index : { found.m_firstBody, found.m_secondBody }) {
                    if (isDynamic(index)) {
                        bodies[static_cast<std::size_t>(index)].m_body->WakeUp();
                    }
                }
            }
        }
        // 島の中に起きた物が 1 つでもあれば、島の全部を起こす（この固定ステップで起きた物は、接触を調べた形と同じく、重力で 1 固定ステップ
        // 落ちる速度から進める）
        std::vector<bool> isIslandAwake(bodies.size(), false);
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            if (bodies[i].m_isDynamic && !bodies[i].m_body->m_isSleeping) {
                isIslandAwake[islands.Find(i)] = true;
            }
        }
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            BodyState& body = bodies[i];
            if (body.m_isDynamic && !body.m_isAwake && isIslandAwake[islands.Find(i)]) {
                body.m_body->WakeUp();
                body.m_isAwake = true;
                const Vector3 fallVelocity = body.m_body->IsGravityEnabled() ? m_gravity * fixedDeltaTime : Vector3::Zero();
                body.m_velocity = fallVelocity;
                body.m_angularVelocity = Vector3::Zero();
                body.m_tentativeVelocity = fallVelocity;
                body.m_tentativeAngularVelocity = Vector3::Zero();
            }
        }

        // 7. 解く: 物体と接点を並べ、速度を解いてから位置を進め、残ったずれを押し戻す
        std::vector<SolverBody> solverBodies(bodies.size());
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const BodyState& body = bodies[i];
            SolverBody& solver = solverBodies[i];
            if (body.m_isDynamic) {
                // 接点は接触を調べた形（解く前の速度で進めた形）の上にあるので、腕もその形の重心から測る
                solver.m_center = body.m_centerOfMass + body.m_tentativeVelocity * fixedDeltaTime;
                if (body.m_isAwake) {
                    solver.m_velocity = body.m_velocity;
                    solver.m_angularVelocity = body.m_angularVelocity;
                    solver.m_inverseMass = body.m_inverseMass;
                    solver.m_inverseInertia = body.m_inverseInertia;
                    solver.m_tentativeVelocity = body.m_tentativeVelocity;
                    solver.m_tentativeAngularVelocity = body.m_tentativeAngularVelocity;
                    solver.m_isIntegrated = true;
                }
            }
            else {
                // Kinematic と、位置を設定できない物: 動かない物として、速さだけを持つ
                solver.m_center = body.m_startPosition;
                solver.m_velocity = body.m_velocity;
                solver.m_angularVelocity = body.m_angularVelocity;
            }
        }
        const std::vector<ContactTable::CachedManifold>& cached = table.GetCachedManifolds();
        std::vector<SolverContact> solverContacts;
        std::vector<std::size_t> solverToFound;
        for (std::size_t foundIndex = 0; foundIndex < founds.size(); ++foundIndex) {
            const FoundContact& found = founds[foundIndex];
            if (!found.m_manifold) {
                continue;
            }
            const auto isAwakeBody = [&bodies](int index) { return index >= 0 && bodies[static_cast<std::size_t>(index)].m_isAwake; };
            if (!isAwakeBody(found.m_firstBody) && !isAwakeBody(found.m_secondBody)) {
                continue;
            }
            SolverContact contact;
            contact.m_bodyA = found.m_firstBody;
            contact.m_bodyB = found.m_secondBody;
            contact.m_normal = found.m_manifold->m_normal;
            contact.m_pointCount = found.m_manifold->m_pointCount;
            contact.m_friction = found.m_friction;
            contact.m_restitution = found.m_restitution;
            contact.m_rollingFriction = found.m_rollingFriction;
            // 温めた始め: 前の固定ステップの同じ組の、近い接点の衝撃から始める
            const auto cachedIt = std::lower_bound(cached.begin(), cached.end(), found.m_record.m_key,
                [](const ContactTable::CachedManifold& entry, std::uint64_t key) { return entry.m_key < key; });
            const ContactTable::CachedManifold* previous = cachedIt != cached.end() && cachedIt->m_key == found.m_record.m_key ? &*cachedIt : nullptr;
            for (int i = 0; i < contact.m_pointCount; ++i) {
                SolverContactPoint& point = contact.m_points[static_cast<std::size_t>(i)];
                point.m_position = found.m_manifold->m_points[static_cast<std::size_t>(i)].m_position;
                point.m_penetration = found.m_manifold->m_points[static_cast<std::size_t>(i)].m_penetration;
                if (previous != nullptr) {
                    float bestDistance = kWarmStartDistance * kWarmStartDistance;
                    for (int j = 0; j < previous->m_pointCount; ++j) {
                        const ContactTable::CachedPoint& old = previous->m_points[static_cast<std::size_t>(j)];
                        const float distance = (old.m_position - point.m_position).LengthSquared();
                        if (distance <= bestDistance) {
                            bestDistance = distance;
                            point.m_normalImpulse = old.m_normalImpulse;
                            point.m_frictionImpulse = old.m_frictionImpulse;
                        }
                    }
                }
            }
            if (previous != nullptr) {
                contact.m_rollingImpulse = previous->m_rollingImpulse;
            }
            solverContacts.push_back(contact);
            solverToFound.push_back(foundIndex);
        }
        // 静的な Collider との接触を後に解く（床や壁を優先する）
        std::vector<std::size_t> order(solverContacts.size());
        std::iota(order.begin(), order.end(), std::size_t { 0 });
        std::stable_sort(order.begin(), order.end(), [&](std::size_t lhs, std::size_t rhs) {
            return !founds[solverToFound[lhs]].m_hasStaticCollider && founds[solverToFound[rhs]].m_hasStaticCollider;
        });
        std::vector<SolverContact> orderedContacts;
        orderedContacts.reserve(order.size());
        for (const std::size_t index : order) {
            orderedContacts.push_back(solverContacts[index]);
        }
        SolverSettings settings;
        settings.m_timeStep = fixedDeltaTime;
        settings.m_iterations = m_solverIterations;
        settings.m_allowedPenetration = m_allowedPenetration;
        settings.m_restitutionThreshold = kRestitutionThreshold;
        SolveVelocities(solverBodies, orderedContacts, settings);
        SolvePositions(solverBodies, orderedContacts, settings);

        // 8. 書き戻す（位置を設定できなかったときは、速度も変えない。動かないまま速度だけが増えないように）
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            BodyState& state = bodies[i];
            Rigidbody& body = *state.m_body;
            Transform& transform = *state.m_transform;
            if (state.m_isAwake) {
                const SolverBody& solved = solverBodies[i];
                Vector3 velocity = ClampLength(solved.m_velocity, m_maxSpeed);
                Vector3 angularVelocity = ClampLength(solved.m_angularVelocity, m_maxAngularSpeed);
                for (int axis = 0; axis < 3; ++axis) {
                    if (body.m_isRotationFrozen[axis]) {
                        (axis == 0 ? angularVelocity.x : axis == 1 ? angularVelocity.y : angularVelocity.z) = 0.0f;
                    }
                }
                Vector3 positionCorrection = solved.m_positionCorrection;
                Vector3 rotationCorrection = solved.m_rotationCorrection;
                // 押し戻しが有限でなくなったら（形がとても大きいなど）、押し戻さない
                if (!IsFinite(positionCorrection) || !IsFinite(rotationCorrection)) {
                    positionCorrection = Vector3::Zero();
                    rotationCorrection = Vector3::Zero();
                }
                const Vector3 centerOfMass = state.m_centerOfMass + velocity * fixedDeltaTime + positionCorrection;
                const Quaternion rotation =
                    (state.m_startRotation * GetRotationDelta(angularVelocity, fixedDeltaTime) * GetRotationDelta(rotationCorrection, 1.0f)).Normalized();
                const Vector3 position = centerOfMass - rotation.Rotate(state.m_localCenterOfMass);
                if (IsFinite(position) && IsFinite(rotation) && transform.TrySetWorldPosition(position)) {
                    transform.SetWorldRotation(rotation);
                    body.m_velocity = velocity;
                    body.m_angularVelocity = angularVelocity;
                }
                // 眠り: 遅い状態が続いた時間を数える
                const bool isResting = velocity.LengthSquared() < kSleepLinearSpeed * kSleepLinearSpeed &&
                    angularVelocity.LengthSquared() < kSleepAngularSpeed * kSleepAngularSpeed;
                body.m_restTime = isResting ? body.m_restTime + fixedDeltaTime : 0.0f;
            }
            body.m_lastPosition = transform.GetWorldPosition();
            body.m_lastRotation = transform.GetWorldRotation();
            body.m_hasLastPose = true;
        }
        // 島の全部が、眠らせる物で、眠るまでの時間を過ぎていれば、島ごと眠らせる
        std::vector<bool> canIslandSleep(bodies.size(), true);
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const BodyState& state = bodies[i];
            if (!state.m_isDynamic) {
                continue;
            }
            // 眠っている物は止めない。起きている物は、眠らせる物で、遅い状態が眠るまでの時間を過ぎたときだけ
            const Rigidbody& body = *state.m_body;
            const bool isReady = !state.m_isAwake || (body.m_isSleepEnabled && body.m_restTime >= body.m_sleepDelay);
            if (!isReady) {
                canIslandSleep[islands.Find(i)] = false;
            }
        }
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            BodyState& state = bodies[i];
            if (state.m_isDynamic && state.m_isAwake && canIslandSleep[islands.Find(i)]) {
                state.m_body->m_isSleeping = true;
                state.m_body->m_velocity = Vector3::Zero();
                state.m_body->m_angularVelocity = Vector3::Zero();
            }
        }

        // 9. 衝撃を接触の組へ移し、温めた始めのために持ち越す
        std::vector<ContactTable::CachedManifold> nextCached;
        nextCached.reserve(orderedContacts.size());
        for (std::size_t i = 0; i < orderedContacts.size(); ++i) {
            const SolverContact& contact = orderedContacts[i];
            FoundContact& found = founds[solverToFound[order[i]]];
            ContactTable::CachedManifold entry;
            entry.m_key = found.m_record.m_key;
            entry.m_pointCount = contact.m_pointCount;
            entry.m_rollingImpulse = contact.m_rollingImpulse;
            float total = 0.0f;
            for (int p = 0; p < contact.m_pointCount; ++p) {
                const SolverContactPoint& point = contact.m_points[static_cast<std::size_t>(p)];
                entry.m_points[static_cast<std::size_t>(p)] = { point.m_position, point.m_normalImpulse, point.m_frictionImpulse };
                total += point.m_normalImpulse;
            }
            found.m_record.m_impulse = total;
            nextCached.push_back(entry);
        }
        std::sort(nextCached.begin(), nextCached.end(), [](const auto& lhs, const auto& rhs) { return lhs.m_key < rhs.m_key; });
        table.SetCachedManifolds(std::move(nextCached));

        // 10. 前の固定ステップの組と比べて、Enter / Stay / Exit を決める（どちらも m_key の昇順なので、並べて進める）
        std::vector<ContactTable::Record> current;
        current.reserve(founds.size());
        for (const FoundContact& found : founds) {
            current.push_back(found.m_record);
        }
        std::vector<ContactTable::Record> exits;
        std::vector<std::pair<ContactTable::Record, ContactEvent>> enterOrStays;
        const std::vector<ContactTable::Record>& previous = table.GetRecords();
        std::size_t previousIndex = 0;
        std::size_t currentIndex = 0;
        while (previousIndex < previous.size() || currentIndex < current.size()) {
            if (currentIndex == current.size() || (previousIndex < previous.size() && previous[previousIndex].m_key < current[currentIndex].m_key)) {
                exits.push_back(previous[previousIndex++]);
            }
            else if (previousIndex == previous.size() || current[currentIndex].m_key < previous[previousIndex].m_key) {
                enterOrStays.emplace_back(current[currentIndex++], ContactEvent::Enter);
            }
            else {
                // 同じ組: Trigger かどうかが変わったら、前の種類の Exit と、新しい種類の Enter にする
                if (previous[previousIndex].m_isTrigger != current[currentIndex].m_isTrigger) {
                    exits.push_back(previous[previousIndex]);
                    enterOrStays.emplace_back(current[currentIndex], ContactEvent::Enter);
                }
                else {
                    enterOrStays.emplace_back(current[currentIndex], ContactEvent::Stay);
                }
                ++previousIndex;
                ++currentIndex;
            }
        }
        table.SetRecords(std::move(current));
        // 接触が終わった物は起こす（支えていた物が無くなったときに、宙に浮いたまま眠らないように）
        for (const ContactTable::Record& record : exits) {
            for (const GameObjectHandle handle : { record.m_first, record.m_second }) {
                if (GameObject* object = scene.Resolve(handle)) {
                    if (Rigidbody* body = object->FindComponent<Rigidbody>()) {
                        body->WakeUp();
                    }
                }
            }
        }

        // 11. コールバックを呼ぶ（表を更新した後なので、呼んだ先で何をされても、この固定ステップの判定は変わらない）。
        //     呼ぶのは、この固定ステップより前から「OnStart が済んで動いている」Component だけ（m_readyStep < step）。
        //     前の固定ステップのコールバックの中か、その後で動き始めたもの（m_readyStep == step - 1。追加された、有効に戻った）は、
        //     続いている組の Enter をまだ受けていないので、
        //     Stay の代わりに Enter を呼び（Trigger の組にも呼ぶ）、終わった組の Exit は呼ばない。こうすると、どの Component にも、
        //     Enter の後に Stay と Exit が来る（止まったときは OnDisable が呼ばれるので、接触を数える Component は、そこで 0 に戻せばそろう）
        const auto notifySide = [&scene, step](GameObjectHandle self, GameObjectHandle other, const ContactTable::Record& record, const Vector3& normal,
                                    ContactEvent event) {
            // 呼ばないのは、自分の GameObject が破棄の予約をされたときだけ。祖先だけが破棄の予約をされた GameObject は、
            // 区切りの前に親を付け替えると残るので、Collider が物理から外れて終わった接触の Exit も含めて呼ぶ（Enter と Exit がそろうように）
            GameObject* object = scene.Resolve(self);
            if (object == nullptr || object->IsPendingDestroy()) {
                return;
            }
            const bool isTrigger = record.m_isTrigger;
            CollisionInfo info;
            info.m_other = other;
            info.m_point = record.m_contact.m_point;
            info.m_normal = normal;
            info.m_penetration = record.m_contact.m_penetration;
            info.m_impulse = event == ContactEvent::Exit ? 0.0f : record.m_impulse;
            object->NotifyReadyComponents([&info, isTrigger, event, step](Component& component) {
                // 前の Component のコールバックの中で、この GameObject の破棄や、この Component の取り除く予約をされたら、呼ばない
                // （無効にされたときと同じ扱い。無効にされたものは NotifyReadyComponents が呼ばない）
                if (component.IsPendingDestroy() || component.GetGameObject().IsPendingDestroy()) {
                    return;
                }
                // この固定ステップのコールバックの中で動き始めたものには、次の固定ステップから呼ぶ
                if (component.m_readyStep >= step) {
                    return;
                }
                const bool hasMissedEnter = component.m_readyStep + 1 == step;
                const auto callEnter = [&component, &info, isTrigger] {
                    if (isTrigger) {
                        component.OnTriggerEnter(info);
                    }
                    else {
                        component.OnCollisionEnter(info);
                    }
                };
                switch (event) {
                case ContactEvent::Enter:
                    callEnter();
                    break;
                case ContactEvent::Stay:
                    if (hasMissedEnter) {
                        callEnter();
                    }
                    else if (!isTrigger) {
                        component.OnCollisionStay(info);
                    }
                    break;
                case ContactEvent::Exit:
                    if (hasMissedEnter) {
                        break;
                    }
                    if (isTrigger) {
                        component.OnTriggerExit(info);
                    }
                    else {
                        component.OnCollisionExit(info);
                    }
                    break;
                }
            });
        };
        const auto notify = [&notifySide](const ContactTable::Record& record, ContactEvent event) {
            // 法線は second から first へ向くので、second の側には逆向きで渡す
            notifySide(record.m_first, record.m_second, record, record.m_contact.m_normal, event);
            notifySide(record.m_second, record.m_first, record, -record.m_contact.m_normal, event);
        };
        for (const ContactTable::Record& record : exits) {
            notify(record, ContactEvent::Exit);
        }
        for (const auto& [record, event] : enterOrStays) {
            notify(record, event);
        }
    }

    void PhysicsSystem::SetGravity(const Vector3& gravity) {
        const bool isFinite = IsFinite(gravity);
        ENGINE_ASSERT(isFinite, "Gravity must be finite.");
        if (isFinite) {
            m_gravity = gravity;
        }
    }

    void PhysicsSystem::SetMaxSpeed(float maxSpeed) {
        const bool isValid = maxSpeed > 0.0f && std::isfinite(maxSpeed);
        ENGINE_ASSERT(isValid, "Max speed must be positive and finite.");
        if (isValid) {
            m_maxSpeed = maxSpeed;
        }
    }

    void PhysicsSystem::SetMaxAngularSpeed(float maxAngularSpeed) {
        const bool isValid = maxAngularSpeed > 0.0f && std::isfinite(maxAngularSpeed);
        ENGINE_ASSERT(isValid, "Max angular speed must be positive and finite.");
        if (isValid) {
            m_maxAngularSpeed = maxAngularSpeed;
        }
    }

    void PhysicsSystem::SetSolverIterations(int solverIterations) {
        ENGINE_ASSERT(solverIterations > 0, "Solver iterations must be positive.");
        if (solverIterations > 0) {
            m_solverIterations = solverIterations;
        }
    }

    void PhysicsSystem::SetAllowedPenetration(float allowedPenetration) {
        const bool isValid = allowedPenetration > 0.0f && std::isfinite(allowedPenetration);
        ENGINE_ASSERT(isValid, "Allowed penetration must be positive and finite.");
        if (isValid) {
            m_allowedPenetration = allowedPenetration;
        }
    }

    bool PhysicsSystem::IsInPhysics(const Component& component) {
        return component.IsReadyToUpdate() && !component.IsPendingDestroy() && !IsPendingDestroyInHierarchy(component.GetGameObject());
    }
} // namespace Engine
