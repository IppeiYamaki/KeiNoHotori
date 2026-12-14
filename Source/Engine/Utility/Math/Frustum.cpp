#include "Engine/Utility/Math/Frustum.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief IsOutside で、見ない面が無いことを表す値。
        constexpr std::size_t kNoSkippedPlane = Frustum::kPlaneCount;

        /// @brief 行列の列 1 つ（行 0〜3 の値。x が行 0）。
        struct MatrixColumn final {
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            float w = 0.0f;
        };

        [[nodiscard]] MatrixColumn GetColumn(const Matrix& matrix, int column) {
            return { matrix.Get(0, column), matrix.Get(1, column), matrix.Get(2, column), matrix.Get(3, column) };
        }

        /// @brief 行列の要素が全部有限か。
        [[nodiscard]] bool IsMatrixFinite(const Matrix& matrix) {
            for (int row = 0; row < 4; ++row) {
                for (int column = 0; column < 4; ++column) {
                    if (!std::isfinite(matrix.Get(row, column))) {
                        return false;
                    }
                }
            }
            return true;
        }

        /// @brief 平面 a·x + b·y + c·z + d ≥ 0 を、法線の長さ 1 の形にする。法線の長さが Math::kEpsilon 以下なら std::nullopt。
        [[nodiscard]] std::optional<FrustumPlane> MakePlane(const MatrixColumn& plane) {
            const float length = std::sqrt(plane.x * plane.x + plane.y * plane.y + plane.z * plane.z);
            if (!std::isfinite(length) || length <= Math::kEpsilon) {
                return std::nullopt;
            }
            return FrustumPlane{ Vector3(plane.x / length, plane.y / length, plane.z / length), plane.w / length };
        }

        [[nodiscard]] MatrixColumn AddColumns(const MatrixColumn& lhs, const MatrixColumn& rhs) { return { lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z, lhs.w + rhs.w }; }
        [[nodiscard]] MatrixColumn SubtractColumns(const MatrixColumn& lhs, const MatrixColumn& rhs) { return { lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z, lhs.w - rhs.w }; }
    } // namespace

    std::optional<Frustum> Frustum::TryFromViewProjection(const Matrix& viewProjection) {
        if (!IsMatrixFinite(viewProjection)) {
            return std::nullopt;
        }
        // クリップの成分 j = 点（x, y, z, 1）× 列 j。各面は「クリップの式 ≥ 0」の式の係数（列の足し引き）
        const MatrixColumn x = GetColumn(viewProjection, 0);
        const MatrixColumn y = GetColumn(viewProjection, 1);
        const MatrixColumn z = GetColumn(viewProjection, 2);
        const MatrixColumn w = GetColumn(viewProjection, 3);
        const std::array<MatrixColumn, kPlaneCount> coefficients = { AddColumns(w, x), SubtractColumns(w, x), AddColumns(w, y), SubtractColumns(w, y), z, SubtractColumns(w, z) };
        Frustum frustum;
        for (std::size_t index = 0; index < kPlaneCount; ++index) {
            const std::optional<FrustumPlane> plane = MakePlane(coefficients[index]);
            if (!plane.has_value()) {
                return std::nullopt;
            }
            frustum.m_planes[index] = *plane;
        }
        return frustum;
    }

    bool Frustum::Intersects(const BoundingSphere& sphere) const { return !IsOutside(sphere, kNoSkippedPlane); }

    bool Frustum::IntersectsIgnoringNearPlane(const BoundingSphere& sphere) const { return !IsOutside(sphere, kNearPlane); }

    const FrustumPlane& Frustum::GetPlane(std::size_t index) const {
        ENGINE_ASSERT(index < kPlaneCount, "Frustum plane index is out of range.");
        return m_planes[index < kPlaneCount ? index : kNearPlane];
    }

    bool Frustum::IsOutside(const BoundingSphere& sphere, std::size_t skipped) const {
        // 確かめられない球は、見えている扱い（間違って消さない）
        if (!IsFinite(sphere.m_center) || !std::isfinite(sphere.m_radius) || sphere.m_radius < 0.0f) {
            return false;
        }
        for (std::size_t index = 0; index < kPlaneCount; ++index) {
            if (index == skipped) {
                continue;
            }
            const FrustumPlane& plane = m_planes[index];
            if (plane.m_normal.Dot(sphere.m_center) + plane.m_distance < -sphere.m_radius) {
                return true;
            }
        }
        return false;
    }

    BoundingSphere MakeWorldBoundingSphere(const Vector3& localMin, const Vector3& localMax, const Matrix& world) {
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        const Vector3 position(world.Get(3, 0), world.Get(3, 1), world.Get(3, 2));
        const bool isBoxValid = IsFinite(localMin) && IsFinite(localMax) && localMin.x <= localMax.x && localMin.y <= localMax.y && localMin.z <= localMax.z;
        if (!IsMatrixFinite(world) || !isBoxValid) {
            return { IsFinite(position) ? position : Vector3::Zero(), kInfinity };
        }
        // 行ベクトルに右から掛ける形なので、行 0〜2 が軸、行 3 が位置（4 列目は見ない）
        const Vector3 axisX(world.Get(0, 0), world.Get(0, 1), world.Get(0, 2));
        const Vector3 axisY(world.Get(1, 0), world.Get(1, 1), world.Get(1, 2));
        const Vector3 axisZ(world.Get(2, 0), world.Get(2, 1), world.Get(2, 2));
        const Vector3 localCenter = (localMin + localMax) * 0.5f;
        const Vector3 halfExtent = (localMax - localMin) * 0.5f;
        const Vector3 center = axisX * localCenter.x + axisY * localCenter.y + axisZ * localCenter.z + position;
        // 中心から隅への向きは ±x・±y・±z の組で、向きの逆の組は同じ長さなので、4 つを見ればよい
        const Vector3 offsetX = axisX * halfExtent.x;
        const Vector3 offsetY = axisY * halfExtent.y;
        const Vector3 offsetZ = axisZ * halfExtent.z;
        const float radiusSquared = std::max({ (offsetX + offsetY + offsetZ).LengthSquared(), (offsetX + offsetY - offsetZ).LengthSquared(),
            (offsetX - offsetY + offsetZ).LengthSquared(), (offsetX - offsetY - offsetZ).LengthSquared() });
        const float radius = std::sqrt(radiusSquared);
        if (!IsFinite(center) || !std::isfinite(radius)) {
            return { IsFinite(position) ? position : Vector3::Zero(), kInfinity };
        }
        return { center, radius };
    }
} // namespace Engine
