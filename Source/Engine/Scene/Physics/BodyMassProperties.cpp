#include "Engine/Scene/Physics/BodyMassProperties.h"

#include <cmath>
#include <cstddef>

#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief 行列の成分が全部有限か。
        [[nodiscard]] bool IsFiniteMatrix(const Matrix3x3& matrix) {
            for (const auto& row : matrix.m_rows) {
                for (const float value : row) {
                    if (!std::isfinite(value)) {
                        return false;
                    }
                }
            }
            return true;
        }

        /// @brief 点 offset だけ離れた所の質量 mass の、平行軸の定理の項 mass (|d|² I − d dᵀ)。
        [[nodiscard]] Matrix3x3 ParallelAxisTerm(const Vector3& offset, float mass) {
            return (Matrix3x3::Diagonal(offset.LengthSquared()) + OuterProduct(offset) * -1.0f) * mass;
        }
    } // namespace

    float GetShapeVolume(const CollisionShape& shape) {
        switch (shape.m_type) {
        case CollisionShapeType::Sphere:
            return 4.0f / 3.0f * Math::kPi * shape.m_radius * shape.m_radius * shape.m_radius;
        case CollisionShapeType::Box:
            return 8.0f * shape.m_halfExtents.x * shape.m_halfExtents.y * shape.m_halfExtents.z;
        case CollisionShapeType::Capsule: {
            const float length = (shape.m_segmentEnd - shape.m_segmentStart).Length();
            const float r = shape.m_radius;
            return Math::kPi * r * r * length + 4.0f / 3.0f * Math::kPi * r * r * r;
        }
        }
        return 0.0f;
    }

    Vector3 GetShapeCentroid(const CollisionShape& shape) {
        if (shape.m_type == CollisionShapeType::Capsule) {
            return (shape.m_segmentStart + shape.m_segmentEnd) * 0.5f;
        }
        return shape.m_center;
    }

    Matrix3x3 GetShapeInertia(const CollisionShape& shape, float mass) {
        switch (shape.m_type) {
        case CollisionShapeType::Sphere:
            return Matrix3x3::Diagonal(0.4f * mass * shape.m_radius * shape.m_radius);
        case CollisionShapeType::Box: {
            // 軸 i のまわり: m (h_j² + h_k²) / 3（h は中心から面までの距離）。ワールドの向きへは Σ I_i a_i a_iᵀ
            const float hx2 = shape.m_halfExtents.x * shape.m_halfExtents.x;
            const float hy2 = shape.m_halfExtents.y * shape.m_halfExtents.y;
            const float hz2 = shape.m_halfExtents.z * shape.m_halfExtents.z;
            const float ix = mass * (hy2 + hz2) / 3.0f;
            const float iy = mass * (hx2 + hz2) / 3.0f;
            const float iz = mass * (hx2 + hy2) / 3.0f;
            return OuterProduct(shape.m_axisX) * ix + OuterProduct(shape.m_axisY) * iy + OuterProduct(shape.m_axisZ) * iz;
        }
        case CollisionShapeType::Capsule: {
            // 円柱（長さ L）と、両端の半球（合わせて 1 つの球）の和。体積の比で質量を分ける
            const Vector3 segment = shape.m_segmentEnd - shape.m_segmentStart;
            const float length = segment.Length();
            const float r = shape.m_radius;
            const float r2 = r * r;
            const float cylinderVolume = Math::kPi * r2 * length;
            const float sphereVolume = 4.0f / 3.0f * Math::kPi * r2 * r;
            const float totalVolume = cylinderVolume + sphereVolume;
            if (!(totalVolume > 0.0f)) {
                return Matrix3x3::Zero();
            }
            const float cylinderMass = mass * cylinderVolume / totalVolume;
            const float sphereMass = mass * sphereVolume / totalVolume;
            const float axial = cylinderMass * r2 * 0.5f + sphereMass * 0.4f * r2;
            // 半球の重心は平らな面から 3r/8。2 つの半球の、カプセルの中心のまわりの横の慣性
            const float hemisphereOffset = length * 0.5f + 3.0f * r / 8.0f;
            const float sphereTransverse = sphereMass * (0.4f * r2 - (9.0f / 64.0f) * r2 + hemisphereOffset * hemisphereOffset);
            const float transverse = cylinderMass * (length * length / 12.0f + r2 / 4.0f) + sphereTransverse;
            if (!(length > 0.0f)) {
                return Matrix3x3::Diagonal(0.4f * mass * r2);
            }
            const Vector3 axis = segment / length;
            return Matrix3x3::Diagonal(transverse) + OuterProduct(axis) * (axial - transverse);
        }
        }
        return Matrix3x3::Zero();
    }

    BodyMassProperties ComputeMassProperties(std::span<const CollisionShape> shapes, float mass, const Vector3& fallbackCenter,
        const std::optional<Vector3>& centerOfMassOverride) {
        BodyMassProperties result;
        float totalVolume = 0.0f;
        Vector3 weightedCenter;
        for (const CollisionShape& shape : shapes) {
            const float volume = GetShapeVolume(shape);
            if (volume > 0.0f && std::isfinite(volume)) {
                totalVolume += volume;
                weightedCenter += GetShapeCentroid(shape) * volume;
            }
        }
        if (!(totalVolume > 0.0f) || !std::isfinite(totalVolume)) {
            result.m_centerOfMass = centerOfMassOverride.value_or(fallbackCenter);
            return result;
        }
        const Vector3 shapesCenter = weightedCenter / totalVolume;
        result.m_centerOfMass = centerOfMassOverride.value_or(shapesCenter);
        for (const CollisionShape& shape : shapes) {
            const float volume = GetShapeVolume(shape);
            if (!(volume > 0.0f) || !std::isfinite(volume)) {
                continue;
            }
            const float shapeMass = mass * volume / totalVolume;
            result.m_inertia = result.m_inertia + GetShapeInertia(shape, shapeMass) +
                ParallelAxisTerm(GetShapeCentroid(shape) - result.m_centerOfMass, shapeMass);
        }
        result.m_hasShapes = IsFiniteMatrix(result.m_inertia);
        if (!result.m_hasShapes) {
            result.m_inertia = Matrix3x3::Zero();
        }
        return result;
    }
} // namespace Engine
