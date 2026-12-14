#include "Engine/Graphics/Terrain/TerrainHeightField.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <utility>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief 三角形の内か外かを見るときの許し（重心の座標の外へのはみ出し。三角形の境の上の点を、どちらの三角形でも落とさない）。
        constexpr float kBarycentricTolerance = 1.0e-5f;
        /// @brief レイの始点のすぐ後ろ（丸めで負になった距離）の当たりを、始点の当たりとして受ける幅（枡の大きさに掛ける）。
        constexpr float kBehindOriginToleranceInCells = 1.0e-5f;

        /// @brief 枡の 4 つの角の高さ。
        struct CellCorners {
            float m_h00 = 0.0f;
            float m_h10 = 0.0f;
            float m_h01 = 0.0f;
            float m_h11 = 0.0f;
        };

        /// @brief 枡の中の三角形の高さの傾き（枡の中の位置 u・v が 1 進むごとの高さの差。メートル）。
        struct TriangleSlope {
            float m_perU = 0.0f;
            float m_perV = 0.0f;
        };

        /// @brief 枡の中の (u, v) を含む三角形の傾き。u >= v なら三角形 (00, 11, 10)、そうでなければ (00, 01, 11)。
        [[nodiscard]] TriangleSlope GetTriangleSlope(const CellCorners& corners, bool isLowerTriangle) {
            if (isLowerTriangle) {
                // (00, 11, 10): h = h00 + u (h10 − h00) + v (h11 − h10)
                return { corners.m_h10 - corners.m_h00, corners.m_h11 - corners.m_h10 };
            }
            // (00, 01, 11): h = h00 + v (h01 − h00) + u (h11 − h01)
            return { corners.m_h11 - corners.m_h01, corners.m_h01 - corners.m_h00 };
        }

        /// @brief 傾き（高さ / メートル）から上向きの法線（長さ 1）を作る。
        [[nodiscard]] Vector3 MakeUpNormal(const TriangleSlope& slope, float cellSize) {
            return Vector3(-slope.m_perU / cellSize, 1.0f, -slope.m_perV / cellSize).Normalized();
        }

        /// @brief レイと三角形の交わりの距離（Möller–Trumbore の形。表と裏の両方）。
        /// @return 交わらない、レイが三角形の面に沿う（行列式が 2 つの辺の長さの積の Math::kEpsilon 倍以下）ときは std::nullopt。距離は負もありうる（始点の後ろ）
        [[nodiscard]] std::optional<float> IntersectTriangle(const Vector3& origin, const Vector3& direction, const Vector3& p0, const Vector3& p1, const Vector3& p2) {
            const Vector3 edge1 = p1 - p0;
            const Vector3 edge2 = p2 - p0;
            const Vector3 p = direction.Cross(edge2);
            const float determinant = edge1.Dot(p);
            if (!(std::fabs(determinant) > Math::kEpsilon * edge1.Length() * edge2.Length())) {
                return std::nullopt;
            }
            const float inverse = 1.0f / determinant;
            const Vector3 t = origin - p0;
            const float u = t.Dot(p) * inverse;
            if (u < -kBarycentricTolerance || u > 1.0f + kBarycentricTolerance) {
                return std::nullopt;
            }
            const Vector3 q = t.Cross(edge1);
            const float v = direction.Dot(q) * inverse;
            if (v < -kBarycentricTolerance || u + v > 1.0f + kBarycentricTolerance) {
                return std::nullopt;
            }
            return edge2.Dot(q) * inverse;
        }

        /// @brief レイを [lo, hi] の板の間に切る（板に平行なら、始点が間にあるかだけを見る）。
        /// @return 切った後の範囲が残れば true
        [[nodiscard]] bool ClipToSlab(float origin, float direction, float lo, float hi, float& enter, float& exit) {
            if (direction == 0.0f) {
                return origin >= lo && origin <= hi;
            }
            float t0 = (lo - origin) / direction;
            float t1 = (hi - origin) / direction;
            if (t0 > t1) {
                std::swap(t0, t1);
            }
            enter = std::max(enter, t0);
            exit = std::min(exit, t1);
            return enter <= exit;
        }
    } // namespace

    std::optional<TerrainHeightField> TerrainHeightField::TryCreate(std::vector<float> heights, std::uint32_t sampleCountX, std::uint32_t sampleCountZ, float cellSize) {
        if (sampleCountX < kMinSampleCount || sampleCountX > kMaxSampleCount || sampleCountZ < kMinSampleCount || sampleCountZ > kMaxSampleCount) {
            ENGINE_LOG_ERROR(std::format("failed: terrain sample counts must be {} to {} (x {}, z {}).", kMinSampleCount, kMaxSampleCount, sampleCountX, sampleCountZ));
            return std::nullopt;
        }
        const std::size_t expectedCount = static_cast<std::size_t>(sampleCountX) * sampleCountZ;
        if (heights.size() != expectedCount) {
            ENGINE_LOG_ERROR(std::format("failed: terrain height count {} does not match the sample counts {} x {} ({}).", heights.size(), sampleCountX, sampleCountZ, expectedCount));
            return std::nullopt;
        }
        if (!std::isfinite(cellSize) || !(cellSize > 0.0f) || cellSize > kMaxCellSize) {
            ENGINE_LOG_ERROR(std::format("failed: terrain cell size must be positive, finite, and at most {} (cell size {}).", kMaxCellSize, cellSize));
            return std::nullopt;
        }
        float minHeight = std::numeric_limits<float>::infinity();
        float maxHeight = -std::numeric_limits<float>::infinity();
        for (std::size_t index = 0; index < heights.size(); ++index) {
            const float height = heights[index];
            if (!std::isfinite(height) || std::fabs(height) > kMaxAbsoluteHeight) {
                ENGINE_LOG_ERROR(std::format("failed: terrain height at ({}, {}) must be finite and within +-{} (height {}).", index % sampleCountX, index / sampleCountX,
                    kMaxAbsoluteHeight, height));
                return std::nullopt;
            }
            minHeight = std::min(minHeight, height);
            maxHeight = std::max(maxHeight, height);
        }
        TerrainHeightField field;
        field.m_heights = std::move(heights);
        field.m_sampleCountX = sampleCountX;
        field.m_sampleCountZ = sampleCountZ;
        field.m_cellSize = cellSize;
        field.m_minHeight = minHeight;
        field.m_maxHeight = maxHeight;
        return field;
    }

    float TerrainHeightField::GetSample(std::uint32_t x, std::uint32_t z) const {
        ENGINE_ASSERT(x < m_sampleCountX && z < m_sampleCountZ, "Terrain sample index is out of range.");
        const std::uint32_t clampedX = std::min(x, m_sampleCountX - 1);
        const std::uint32_t clampedZ = std::min(z, m_sampleCountZ - 1);
        return m_heights[static_cast<std::size_t>(clampedZ) * m_sampleCountX + clampedX];
    }

    bool TerrainHeightField::TryLocateCell(float x, float z, std::uint32_t& outCellX, std::uint32_t& outCellZ, float& outU, float& outV) const {
        // 外か（縁の上は含む）。大きさと比べる（枡の数と比べると、大きさちょうどの点が割り算の丸めで外になりうる）
        if (!std::isfinite(x) || !std::isfinite(z) || x < 0.0f || z < 0.0f || x > GetSizeX() || z > GetSizeZ()) {
            return false;
        }
        const float cellsX = x / m_cellSize;
        const float cellsZ = z / m_cellSize;
        outCellX = std::min(static_cast<std::uint32_t>(cellsX), GetCellCountX() - 1);
        outCellZ = std::min(static_cast<std::uint32_t>(cellsZ), GetCellCountZ() - 1);
        outU = std::clamp(cellsX - static_cast<float>(outCellX), 0.0f, 1.0f);
        outV = std::clamp(cellsZ - static_cast<float>(outCellZ), 0.0f, 1.0f);
        return true;
    }

    std::optional<float> TerrainHeightField::TryGetHeight(float x, float z) const {
        std::uint32_t cellX = 0;
        std::uint32_t cellZ = 0;
        float u = 0.0f;
        float v = 0.0f;
        if (!TryLocateCell(x, z, cellX, cellZ, u, v)) {
            return std::nullopt;
        }
        const CellCorners corners{ GetSample(cellX, cellZ), GetSample(cellX + 1, cellZ), GetSample(cellX, cellZ + 1), GetSample(cellX + 1, cellZ + 1) };
        const bool isLowerTriangle = u >= v;
        const TriangleSlope slope = GetTriangleSlope(corners, isLowerTriangle);
        // (00, 11, 10) は h00 + u ×（u の傾き）+ v ×（v の傾き）。(00, 01, 11) も同じ形（傾きの値が違う）
        return corners.m_h00 + u * slope.m_perU + v * slope.m_perV;
    }

    std::optional<Vector3> TerrainHeightField::TryGetNormal(float x, float z) const {
        std::uint32_t cellX = 0;
        std::uint32_t cellZ = 0;
        float u = 0.0f;
        float v = 0.0f;
        if (!TryLocateCell(x, z, cellX, cellZ, u, v)) {
            return std::nullopt;
        }
        const CellCorners corners{ GetSample(cellX, cellZ), GetSample(cellX + 1, cellZ), GetSample(cellX, cellZ + 1), GetSample(cellX + 1, cellZ + 1) };
        return MakeUpNormal(GetTriangleSlope(corners, u >= v), m_cellSize);
    }

    std::optional<TerrainRayHit> TerrainHeightField::TryRaycast(const Ray& ray, float maxDistance) const {
        if (!ray.IsValid() || !(maxDistance > 0.0f)) {
            return std::nullopt; // NaN の距離も、ここで外す
        }
        const Vector3& origin = ray.GetOrigin();
        const Vector3& direction = ray.GetDirection();
        // 地形を囲む箱（x と z は大きさ、y は高さの最小と最大）に切る。箱の外を通るレイは、枡を辿らずに外す
        float enter = 0.0f;
        float exit = maxDistance;
        if (!ClipToSlab(origin.x, direction.x, 0.0f, GetSizeX(), enter, exit) || !ClipToSlab(origin.y, direction.y, m_minHeight, m_maxHeight, enter, exit) ||
            !ClipToSlab(origin.z, direction.z, 0.0f, GetSizeZ(), enter, exit)) {
            return std::nullopt;
        }
        // 枡を、レイの xz の影が入る順に辿る（2 次元の DDA）。当たりはその枡の中の点なので、最初に当たった枡の当たりが一番近い
        const Vector3 start = origin + direction * enter;
        const auto lastCellX = static_cast<std::int64_t>(GetCellCountX()) - 1;
        const auto lastCellZ = static_cast<std::int64_t>(GetCellCountZ()) - 1;
        std::int64_t cellX = std::clamp(static_cast<std::int64_t>(std::floor(start.x / m_cellSize)), std::int64_t{ 0 }, lastCellX);
        std::int64_t cellZ = std::clamp(static_cast<std::int64_t>(std::floor(start.z / m_cellSize)), std::int64_t{ 0 }, lastCellZ);
        const std::int64_t stepX = direction.x > 0.0f ? 1 : (direction.x < 0.0f ? -1 : 0);
        const std::int64_t stepZ = direction.z > 0.0f ? 1 : (direction.z < 0.0f ? -1 : 0);
        constexpr float infinity = std::numeric_limits<float>::infinity();
        const auto nextBoundary = [this](std::int64_t cell, std::int64_t step, float from, float along) {
            if (step == 0) {
                return infinity;
            }
            const float boundary = static_cast<float>(step > 0 ? cell + 1 : cell) * m_cellSize;
            return (boundary - from) / along;
        };
        float nextX = nextBoundary(cellX, stepX, origin.x, direction.x);
        float nextZ = nextBoundary(cellZ, stepZ, origin.z, direction.z);
        const float deltaX = stepX != 0 ? m_cellSize / std::fabs(direction.x) : infinity;
        const float deltaZ = stepZ != 0 ? m_cellSize / std::fabs(direction.z) : infinity;
        const float behindTolerance = kBehindOriginToleranceInCells * std::max(1.0f, m_cellSize);
        // 辿る枡は多くても x と z の枡の数の和 + 1（念のため、回す数に上限を置く）
        const std::int64_t maxSteps = lastCellX + lastCellZ + 3;
        for (std::int64_t stepIndex = 0; stepIndex < maxSteps; ++stepIndex) {
            const auto ux = static_cast<std::uint32_t>(cellX);
            const auto uz = static_cast<std::uint32_t>(cellZ);
            const CellCorners corners{ GetSample(ux, uz), GetSample(ux + 1, uz), GetSample(ux, uz + 1), GetSample(ux + 1, uz + 1) };
            // 枡の角 00 を原点にした空間で解く（大きな座標の桁落ちを避ける）
            const float cornerX = static_cast<float>(ux) * m_cellSize;
            const float cornerZ = static_cast<float>(uz) * m_cellSize;
            const Vector3 localOrigin(origin.x - cornerX, origin.y - corners.m_h00, origin.z - cornerZ);
            const Vector3 p00(0.0f, 0.0f, 0.0f);
            const Vector3 p10(m_cellSize, corners.m_h10 - corners.m_h00, 0.0f);
            const Vector3 p01(0.0f, corners.m_h01 - corners.m_h00, m_cellSize);
            const Vector3 p11(m_cellSize, corners.m_h11 - corners.m_h00, m_cellSize);
            std::optional<TerrainRayHit> best;
            const auto consider = [&](const std::optional<float>& distance, bool isLowerTriangle) {
                if (!distance || *distance < -behindTolerance || *distance > maxDistance) {
                    return;
                }
                const float clamped = std::max(*distance, 0.0f);
                if (best && best->m_distance <= clamped) {
                    return;
                }
                best = TerrainRayHit{ origin + direction * clamped, MakeUpNormal(GetTriangleSlope(corners, isLowerTriangle), m_cellSize), clamped };
            };
            consider(IntersectTriangle(localOrigin, direction, p00, p01, p11), false);
            consider(IntersectTriangle(localOrigin, direction, p00, p11, p10), true);
            if (best) {
                return best;
            }
            // 次の枡へ（x と z の境のうち近い方を越える）。越える所が切った範囲の終わりより先なら、もう当たらない
            if (std::min(nextX, nextZ) > exit) {
                break;
            }
            if (nextX < nextZ) {
                cellX += stepX;
                nextX += deltaX;
            }
            else {
                cellZ += stepZ;
                nextZ += deltaZ;
            }
            if (cellX < 0 || cellX > lastCellX || cellZ < 0 || cellZ > lastCellZ) {
                break;
            }
        }
        return std::nullopt;
    }
} // namespace Engine
