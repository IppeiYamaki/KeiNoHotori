#include "Engine/Scene/Physics/ContactSolver.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace Engine {
    namespace {
        /// @brief 静的な Collider の側（番号 -1）に使う、動かない物体。
        const SolverBody kStaticBody {};

        [[nodiscard]] const SolverBody& GetBody(std::span<SolverBody> bodies, int index) {
            return index >= 0 ? bodies[static_cast<std::size_t>(index)] : kStaticBody;
        }

        [[nodiscard]] SolverBody* FindBody(std::span<SolverBody> bodies, int index) {
            return index >= 0 ? &bodies[static_cast<std::size_t>(index)] : nullptr;
        }

        /// @brief 物体の点（重心からの腕 offset）の速度。
        [[nodiscard]] Vector3 GetPointVelocity(const Vector3& velocity, const Vector3& angularVelocity, const Vector3& offset) {
            return velocity + angularVelocity.Cross(offset);
        }

        /// @brief 向き direction の衝撃 1 に対する、物体の点の速さの変わり（有効質量の逆の、物体 1 つ分）。
        [[nodiscard]] float GetInverseEffectiveMass(const SolverBody& body, const Vector3& offset, const Vector3& direction) {
            const Vector3 arm = offset.Cross(direction);
            return body.m_inverseMass + body.m_inverseInertia.Multiply(arm).Cross(offset).Dot(direction);
        }

        /// @brief 衝撃 impulse を、腕 offset の点に足す（A には +、B には − で呼ぶ）。
        void ApplyImpulse(SolverBody* body, const Vector3& offset, const Vector3& impulse) {
            if (body == nullptr) {
                return;
            }
            body->m_velocity += impulse * body->m_inverseMass;
            body->m_angularVelocity += body->m_inverseInertia.Multiply(offset.Cross(impulse));
        }

        /// @brief 角の衝撃 angularImpulse を足す。
        void ApplyAngularImpulse(SolverBody* body, const Vector3& angularImpulse) {
            if (body == nullptr) {
                return;
            }
            body->m_angularVelocity += body->m_inverseInertia.Multiply(angularImpulse);
        }

        /// @brief 法線 normal に直交する、長さ 1 の 2 つの向き。
        [[nodiscard]] std::array<Vector3, 2> BuildTangents(const Vector3& normal) {
            const Vector3 reference = std::fabs(normal.y) < 0.9f ? Vector3::Up() : Vector3::Right();
            const Vector3 first = (reference - normal * normal.Dot(reference)).Normalized();
            return { first, normal.Cross(first) };
        }

        [[nodiscard]] float SafeInverse(float value) { return value > 0.0f && std::isfinite(value) ? 1.0f / value : 0.0f; }

        /// @brief 点の、この固定ステップで物理が動かす量（速度を解いた後 − 接触を調べた形を作った時）。
        [[nodiscard]] Vector3 GetSolvedDisplacement(const SolverBody& body, const Vector3& offset, float timeStep) {
            if (!body.m_isIntegrated) {
                return Vector3::Zero();
            }
            const Vector3 velocityChange = body.m_velocity - body.m_tentativeVelocity;
            const Vector3 angularChange = body.m_angularVelocity - body.m_tentativeAngularVelocity;
            return (velocityChange + angularChange.Cross(offset)) * timeStep;
        }

        /// @brief 押し戻しで動かした量の、点での動き。
        [[nodiscard]] Vector3 GetCorrectionDisplacement(const SolverBody& body, const Vector3& offset) {
            return body.m_positionCorrection + body.m_rotationCorrection.Cross(offset);
        }
    } // namespace

    void SolveVelocities(std::span<SolverBody> bodies, std::span<SolverContact> contacts, const SolverSettings& settings) {
        const float timeStep = settings.m_timeStep;
        // 1. 準備: 接点の腕、有効質量、目標の速さ（全部の接触の目標を、温めた始めを足す前の速度で決める。跳ね返りに使う近づく速さが、
        //    ほかの接触の温めた始めでずれないように）
        for (SolverContact& contact : contacts) {
            const SolverBody& bodyA = GetBody(bodies, contact.m_bodyA);
            const SolverBody& bodyB = GetBody(bodies, contact.m_bodyB);
            const Vector3& normal = contact.m_normal;
            contact.m_tangents = BuildTangents(normal);
            float radiusSum = 0.0f;
            for (int i = 0; i < contact.m_pointCount; ++i) {
                SolverContactPoint& point = contact.m_points[static_cast<std::size_t>(i)];
                point.m_offsetA = point.m_position - bodyA.m_center;
                point.m_offsetB = point.m_position - bodyB.m_center;
                // 転がりの抵抗の腕は、物理で動かす側の重心から接点まで（静的な Collider と Kinematic の物の腕は、置き場所で変わるので使わない）
                float arm = 0.0f;
                int armCount = 0;
                if (bodyA.m_isIntegrated) {
                    arm += point.m_offsetA.Length();
                    ++armCount;
                }
                if (bodyB.m_isIntegrated) {
                    arm += point.m_offsetB.Length();
                    ++armCount;
                }
                radiusSum += armCount > 0 ? arm / static_cast<float>(armCount) : 0.0f;
                point.m_normalMass = SafeInverse(GetInverseEffectiveMass(bodyA, point.m_offsetA, normal) + GetInverseEffectiveMass(bodyB, point.m_offsetB, normal));
                for (std::size_t t = 0; t < 2; ++t) {
                    point.m_tangentMass[t] = SafeInverse(GetInverseEffectiveMass(bodyA, point.m_offsetA, contact.m_tangents[t]) +
                        GetInverseEffectiveMass(bodyB, point.m_offsetB, contact.m_tangents[t]));
                    point.m_tangentImpulse[t] = point.m_frictionImpulse.Dot(contact.m_tangents[t]);
                }
                // 解く前の、法線の向きの近づく速さ（負なら近づく）
                const Vector3 relative = GetPointVelocity(bodyA.m_velocity, bodyA.m_angularVelocity, point.m_offsetA) -
                    GetPointVelocity(bodyB.m_velocity, bodyB.m_angularVelocity, point.m_offsetB);
                const float normalVelocity = relative.Dot(normal);
                // 接触を調べた形は、物理で動かす物を解く前の速度で進めたもの。その動きを戻して、固定ステップの始めのめり込みを見積もる
                const Vector3 tentative = GetPointVelocity(bodyA.m_tentativeVelocity, bodyA.m_tentativeAngularVelocity, point.m_offsetA) -
                    GetPointVelocity(bodyB.m_tentativeVelocity, bodyB.m_tentativeAngularVelocity, point.m_offsetB);
                const float startPenetration = point.m_penetration + tentative.Dot(normal) * timeStep;
                // 離れていれば、触れるまで近づいてよい（負の目標。触れる固定ステップで、必ず押す衝撃が出る）。
                // 触れていれば近づかない（めり込みは位置で直す。浅い接点だけを沈ませると、角ごとに沈み方がそろわず、積み重ねが揺れる）
                float target = std::min(startPenetration, 0.0f) / timeStep;
                // 跳ね返る（係数が 0 なら、浅いときに近づいてよい速さを、そのまま残す）
                if (contact.m_restitution > 0.0f && normalVelocity < -settings.m_restitutionThreshold) {
                    target = std::max(target, -contact.m_restitution * normalVelocity);
                }
                point.m_targetVelocity = target;
            }
            contact.m_rollingRadius = contact.m_pointCount > 0 ? radiusSum / static_cast<float>(contact.m_pointCount) : 0.0f;
            for (std::size_t t = 0; t < 2; ++t) {
                const Vector3& axis = contact.m_tangents[t];
                contact.m_rollingMass[t] = SafeInverse(axis.Dot(bodyA.m_inverseInertia.Multiply(axis)) + axis.Dot(bodyB.m_inverseInertia.Multiply(axis)));
                contact.m_rollingTangentImpulse[t] = contact.m_rollingImpulse.Dot(axis);
            }
        }
        // 2. 温めた始め（前の固定ステップの衝撃を足す）
        for (SolverContact& contact : contacts) {
            const Vector3& normal = contact.m_normal;
            SolverBody* a = FindBody(bodies, contact.m_bodyA);
            SolverBody* b = FindBody(bodies, contact.m_bodyB);
            for (int i = 0; i < contact.m_pointCount; ++i) {
                SolverContactPoint& point = contact.m_points[static_cast<std::size_t>(i)];
                const Vector3 impulse = normal * point.m_normalImpulse + contact.m_tangents[0] * point.m_tangentImpulse[0] +
                    contact.m_tangents[1] * point.m_tangentImpulse[1];
                ApplyImpulse(a, point.m_offsetA, impulse);
                ApplyImpulse(b, point.m_offsetB, -impulse);
            }
            const Vector3 rolling = contact.m_tangents[0] * contact.m_rollingTangentImpulse[0] + contact.m_tangents[1] * contact.m_rollingTangentImpulse[1];
            ApplyAngularImpulse(a, rolling);
            ApplyAngularImpulse(b, -rolling);
        }

        // 3. 繰り返し（摩擦 → 法線 → 転がりの抵抗）
        for (int iteration = 0; iteration < settings.m_iterations; ++iteration) {
            for (SolverContact& contact : contacts) {
                SolverBody* a = FindBody(bodies, contact.m_bodyA);
                SolverBody* b = FindBody(bodies, contact.m_bodyB);
                const Vector3& normal = contact.m_normal;
                float totalNormalImpulse = 0.0f;
                for (int i = 0; i < contact.m_pointCount; ++i) {
                    SolverContactPoint& point = contact.m_points[static_cast<std::size_t>(i)];
                    // 摩擦（2 つの向きを解いてから、法線の衝撃 × 係数の円に収める）
                    const SolverBody& bodyA = GetBody(bodies, contact.m_bodyA);
                    const SolverBody& bodyB = GetBody(bodies, contact.m_bodyB);
                    const Vector3 relative = GetPointVelocity(bodyA.m_velocity, bodyA.m_angularVelocity, point.m_offsetA) -
                        GetPointVelocity(bodyB.m_velocity, bodyB.m_angularVelocity, point.m_offsetB);
                    std::array<float, 2> desired {};
                    for (std::size_t t = 0; t < 2; ++t) {
                        desired[t] = point.m_tangentImpulse[t] - relative.Dot(contact.m_tangents[t]) * point.m_tangentMass[t];
                    }
                    const float maxFriction = contact.m_friction * point.m_normalImpulse;
                    const float desiredLength = std::sqrt(desired[0] * desired[0] + desired[1] * desired[1]);
                    if (desiredLength > maxFriction) {
                        const float scale = desiredLength > 0.0f ? maxFriction / desiredLength : 0.0f;
                        desired[0] *= scale;
                        desired[1] *= scale;
                    }
                    const Vector3 frictionChange = contact.m_tangents[0] * (desired[0] - point.m_tangentImpulse[0]) +
                        contact.m_tangents[1] * (desired[1] - point.m_tangentImpulse[1]);
                    point.m_tangentImpulse = desired;
                    ApplyImpulse(a, point.m_offsetA, frictionChange);
                    ApplyImpulse(b, point.m_offsetB, -frictionChange);

                    // 法線（たまった衝撃が 0 を下回らないように）
                    const SolverBody& nowA = GetBody(bodies, contact.m_bodyA);
                    const SolverBody& nowB = GetBody(bodies, contact.m_bodyB);
                    const float normalVelocity = (GetPointVelocity(nowA.m_velocity, nowA.m_angularVelocity, point.m_offsetA) -
                        GetPointVelocity(nowB.m_velocity, nowB.m_angularVelocity, point.m_offsetB))
                                                     .Dot(normal);
                    const float accumulated = std::max(point.m_normalImpulse + (point.m_targetVelocity - normalVelocity) * point.m_normalMass, 0.0f);
                    const float change = accumulated - point.m_normalImpulse;
                    point.m_normalImpulse = accumulated;
                    ApplyImpulse(a, point.m_offsetA, normal * change);
                    ApplyImpulse(b, point.m_offsetB, normal * -change);
                    totalNormalImpulse += accumulated;
                }
                // 転がりの抵抗（法線のまわり以外の、角速度の差を減らす。上限は 係数 × 法線の衝撃 × 腕の長さ）
                if (contact.m_rollingFriction > 0.0f) {
                    const SolverBody& bodyA = GetBody(bodies, contact.m_bodyA);
                    const SolverBody& bodyB = GetBody(bodies, contact.m_bodyB);
                    const Vector3 relativeAngular = bodyA.m_angularVelocity - bodyB.m_angularVelocity;
                    std::array<float, 2> desired {};
                    for (std::size_t t = 0; t < 2; ++t) {
                        desired[t] = contact.m_rollingTangentImpulse[t] - relativeAngular.Dot(contact.m_tangents[t]) * contact.m_rollingMass[t];
                    }
                    const float maxRolling = contact.m_rollingFriction * totalNormalImpulse * contact.m_rollingRadius;
                    const float desiredLength = std::sqrt(desired[0] * desired[0] + desired[1] * desired[1]);
                    if (desiredLength > maxRolling) {
                        const float scale = desiredLength > 0.0f ? maxRolling / desiredLength : 0.0f;
                        desired[0] *= scale;
                        desired[1] *= scale;
                    }
                    const Vector3 change = contact.m_tangents[0] * (desired[0] - contact.m_rollingTangentImpulse[0]) +
                        contact.m_tangents[1] * (desired[1] - contact.m_rollingTangentImpulse[1]);
                    contact.m_rollingTangentImpulse = desired;
                    ApplyAngularImpulse(a, change);
                    ApplyAngularImpulse(b, -change);
                }
            }
        }

        // 4. たまった衝撃を、次の固定ステップの温めた始めのために返す
        for (SolverContact& contact : contacts) {
            for (int i = 0; i < contact.m_pointCount; ++i) {
                SolverContactPoint& point = contact.m_points[static_cast<std::size_t>(i)];
                point.m_frictionImpulse = contact.m_tangents[0] * point.m_tangentImpulse[0] + contact.m_tangents[1] * point.m_tangentImpulse[1];
            }
            contact.m_rollingImpulse = contact.m_tangents[0] * contact.m_rollingTangentImpulse[0] + contact.m_tangents[1] * contact.m_rollingTangentImpulse[1];
        }
    }

    void SolvePositions(std::span<SolverBody> bodies, std::span<SolverContact> contacts, const SolverSettings& settings) {
        // 速度を解いた後の位置での、めり込みの見積もり（押し戻しの前）
        for (SolverContact& contact : contacts) {
            const SolverBody& bodyA = GetBody(bodies, contact.m_bodyA);
            const SolverBody& bodyB = GetBody(bodies, contact.m_bodyB);
            for (int i = 0; i < contact.m_pointCount; ++i) {
                SolverContactPoint& point = contact.m_points[static_cast<std::size_t>(i)];
                const Vector3 moved = GetSolvedDisplacement(bodyA, point.m_offsetA, settings.m_timeStep) -
                    GetSolvedDisplacement(bodyB, point.m_offsetB, settings.m_timeStep);
                point.m_estimatedPenetration = point.m_penetration - moved.Dot(contact.m_normal);
            }
        }
        for (int iteration = 0; iteration < settings.m_iterations; ++iteration) {
            for (SolverContact& contact : contacts) {
                SolverBody* a = FindBody(bodies, contact.m_bodyA);
                SolverBody* b = FindBody(bodies, contact.m_bodyB);
                const Vector3& normal = contact.m_normal;
                for (int i = 0; i < contact.m_pointCount; ++i) {
                    const SolverContactPoint& point = contact.m_points[static_cast<std::size_t>(i)];
                    const SolverBody& bodyA = GetBody(bodies, contact.m_bodyA);
                    const SolverBody& bodyB = GetBody(bodies, contact.m_bodyB);
                    const Vector3 corrected = GetCorrectionDisplacement(bodyA, point.m_offsetA) - GetCorrectionDisplacement(bodyB, point.m_offsetB);
                    const float penetration = point.m_estimatedPenetration - corrected.Dot(normal);
                    const float error = penetration - settings.m_allowedPenetration;
                    if (!(error > 0.0f)) {
                        continue;
                    }
                    const float impulse = error * settings.m_positionCorrectionRate * point.m_normalMass;
                    if (a != nullptr && a->m_isIntegrated) {
                        a->m_positionCorrection += normal * (impulse * a->m_inverseMass);
                        a->m_rotationCorrection += a->m_inverseInertia.Multiply(point.m_offsetA.Cross(normal * impulse));
                    }
                    if (b != nullptr && b->m_isIntegrated) {
                        b->m_positionCorrection -= normal * (impulse * b->m_inverseMass);
                        b->m_rotationCorrection -= b->m_inverseInertia.Multiply(point.m_offsetB.Cross(normal * impulse));
                    }
                }
            }
        }
    }
} // namespace Engine
