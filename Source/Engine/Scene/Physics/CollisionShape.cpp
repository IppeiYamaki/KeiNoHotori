#include "Engine/Scene/Physics/CollisionShape.h"

#include <algorithm>
#include <cmath>

#include "Engine/Utility/Assert.h"

namespace Engine {
    CollisionShape CollisionShape::FromSphere(const Vector3& center, float radius) {
        CollisionShape shape;
        shape.m_type = CollisionShapeType::Sphere;
        shape.m_center = center;
        shape.m_radius = radius;
        return shape;
    }

    CollisionShape CollisionShape::FromBox(const Vector3& center, const Quaternion& rotation, const Vector3& halfExtents) {
        // 長さが 1 でない回転で回すと、軸の長さが 1 でなくなり、箱のローカルの座標がずれるので、先に 1 にする。
        // 一番大きい成分で割ってから 1 にする（成分がとても大きい・小さいと、そのまま 2 乗したときに float の範囲を外れるため）
        // 有限かは成分ごとに確かめる（NaN があると、std::max の結果は並び順で変わり、NaN を拾わないことがあるため）
        const bool isFinite = std::isfinite(rotation.x) && std::isfinite(rotation.y) && std::isfinite(rotation.z) && std::isfinite(rotation.w);
        const float largest = isFinite ? std::max({ std::fabs(rotation.x), std::fabs(rotation.y), std::fabs(rotation.z), std::fabs(rotation.w) }) : 0.0f;
        const bool isValid = largest > 0.0f;
        ENGINE_ASSERT(isValid, "Box rotation must be finite and non-zero.");
        const Quaternion unitRotation = isValid
            ? Quaternion(rotation.x / largest, rotation.y / largest, rotation.z / largest, rotation.w / largest).Normalized()
            : Quaternion::Identity();
        return FromBoxAxes(center, unitRotation.Rotate(Vector3::Right()), unitRotation.Rotate(Vector3::Up()), unitRotation.Rotate(Vector3::Forward()),
            halfExtents);
    }

    CollisionShape CollisionShape::FromBoxAxes(const Vector3& center, const Vector3& axisX, const Vector3& axisY, const Vector3& axisZ,
        const Vector3& halfExtents) {
        CollisionShape shape;
        shape.m_type = CollisionShapeType::Box;
        shape.m_center = center;
        shape.m_axisX = axisX;
        shape.m_axisY = axisY;
        shape.m_axisZ = axisZ;
        shape.m_halfExtents = halfExtents;
        return shape;
    }

    CollisionShape CollisionShape::FromCapsule(const Vector3& segmentStart, const Vector3& segmentEnd, float radius) {
        CollisionShape shape;
        shape.m_type = CollisionShapeType::Capsule;
        shape.m_center = (segmentStart + segmentEnd) * 0.5f;
        shape.m_segmentStart = segmentStart;
        shape.m_segmentEnd = segmentEnd;
        shape.m_radius = radius;
        return shape;
    }

    CollisionShape GetBoundingSphere(const CollisionShape& shape) {
        switch (shape.m_type) {
        case CollisionShapeType::Sphere:
            return CollisionShape::FromSphere(shape.m_center, shape.m_radius);
        case CollisionShapeType::Box:
            return CollisionShape::FromSphere(shape.m_center, shape.m_halfExtents.Length());
        case CollisionShapeType::Capsule:
            return CollisionShape::FromSphere(shape.m_center, (shape.m_segmentEnd - shape.m_segmentStart).Length() * 0.5f + shape.m_radius);
        }
        return CollisionShape::FromSphere(shape.m_center, 0.0f);
    }
} // namespace Engine
