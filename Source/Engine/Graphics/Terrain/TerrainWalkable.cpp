#include "Engine/Graphics/Terrain/TerrainWalkable.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <utility>
#include <vector>

#include "Engine/Graphics/Terrain/TerrainHeightField.h"
#include "Engine/Graphics/Terrain/TerrainRiverCarve.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        constexpr std::uint8_t kWalkable = 255;
        constexpr std::uint8_t kBlocked = 0;

        /// @brief 枡の 2 つの三角形（(00, 11, 10) と (00, 01, 11)。TerrainHeightField の分け方）のうち、急な方の傾き（度）。
        [[nodiscard]] float ComputeCellSlopeDegrees(const TerrainHeightField& field, std::uint32_t cellX, std::uint32_t cellZ) {
            const float h00 = field.GetSample(cellX, cellZ);
            const float h10 = field.GetSample(cellX + 1, cellZ);
            const float h01 = field.GetSample(cellX, cellZ + 1);
            const float h11 = field.GetSample(cellX + 1, cellZ + 1);
            // 三角形ごとの、x の向きと z の向きに 1 枡進んだときの高さの差
            const float lowerX = h10 - h00;
            const float lowerZ = h11 - h10;
            const float upperX = h11 - h01;
            const float upperZ = h01 - h00;
            const float steepest = std::sqrt(std::max(lowerX * lowerX + lowerZ * lowerZ, upperX * upperX + upperZ * upperZ)) / field.GetCellSize();
            return Math::ToDegrees(std::atan(steepest));
        }

        /// @brief 範囲の線の中の点を kWalkable にする（走査線。行ごとに、線との交わりを x の順に並べ、奇数番目から偶数番目までが中）。
        void FillInsideBoundary(std::vector<std::uint8_t>& values, std::uint32_t sampleCountX, std::uint32_t sampleCountZ, float cellSize, std::span<const Vector3> boundary) {
            const float lastIndex = static_cast<float>(sampleCountX - 1);
            std::vector<float> crossings;
            for (std::uint32_t z = 0; z < sampleCountZ; ++z) {
                const float rowZ = static_cast<float>(z) * cellSize;
                crossings.clear();
                for (std::size_t index = 0; index < boundary.size(); ++index) {
                    const Vector3& from = boundary[index];
                    const Vector3& to = boundary[(index + 1) % boundary.size()];
                    // 辺の片方の端だけが行より上（z が行以下）なら、行と交わる（端がちょうど行の上の辺を、2 回数えない決まり）
                    if ((from.z <= rowZ) != (to.z <= rowZ)) {
                        crossings.push_back(from.x + (rowZ - from.z) * (to.x - from.x) / (to.z - from.z));
                    }
                }
                std::sort(crossings.begin(), crossings.end());
                for (std::size_t index = 0; index + 1 < crossings.size(); index += 2) {
                    // 交わりから次の交わりの手前まで（次の交わりは含まない）
                    const float firstValue = std::max(std::ceil(crossings[index] / cellSize), 0.0f);
                    if (!(firstValue <= lastIndex)) {
                        continue;
                    }
                    for (auto x = static_cast<std::uint32_t>(firstValue); x < sampleCountX && static_cast<float>(x) * cellSize < crossings[index + 1]; ++x) {
                        values[static_cast<std::size_t>(z) * sampleCountX + x] = kWalkable;
                    }
                }
            }
        }
    } // namespace

    std::optional<TerrainValueLayer> TryBuildTerrainWalkableLayer(const TerrainHeightField& field, const TerrainRiverField* riverField, std::span<const Vector3> boundary,
        const TerrainWalkableRule& rule) {
        if (!(rule.m_maxSlopeDegrees >= 0.0f) || !(rule.m_maxSlopeDegrees <= 90.0f) || !std::isfinite(rule.m_maxWaterDepth) || rule.m_maxWaterDepth < 0.0f) {
            ENGINE_LOG_ERROR(std::format("failed: terrain walkable rule is not valid (max slope {} must be 0 to 90 degrees, max water depth {} must be 0 or more).",
                rule.m_maxSlopeDegrees, rule.m_maxWaterDepth));
            return std::nullopt;
        }
        const std::uint32_t sampleCountX = field.GetSampleCountX();
        const std::uint32_t sampleCountZ = field.GetSampleCountZ();
        const std::size_t sampleCount = static_cast<std::size_t>(sampleCountX) * sampleCountZ;
        if (riverField != nullptr && (riverField->m_sampleCountX != sampleCountX || riverField->m_sampleCountZ != sampleCountZ ||
                                         riverField->m_shoreDistances.size() != sampleCount || riverField->m_waterLevels.size() != sampleCount)) {
            ENGINE_LOG_ERROR(std::format("failed: terrain walkable river field ({} x {} samples, {} distances, {} levels) does not match the terrain ({} x {} samples).",
                riverField->m_sampleCountX, riverField->m_sampleCountZ, riverField->m_shoreDistances.size(), riverField->m_waterLevels.size(), sampleCountX, sampleCountZ));
            return std::nullopt;
        }
        const bool isBoundaryValid = boundary.empty() || (boundary.size() >= 3 && std::all_of(boundary.begin(), boundary.end(),
                                                                                  [](const Vector3& corner) { return std::isfinite(corner.x) && std::isfinite(corner.z); }));
        if (!isBoundaryValid) {
            ENGINE_LOG_ERROR(std::format("failed: terrain walkable boundary needs 3 or more finite corners, or none ({} given).", boundary.size()));
            return std::nullopt;
        }
        // 1. 範囲の線の中（線が無ければ、全部）
        std::vector<std::uint8_t> values(sampleCount, boundary.empty() ? kWalkable : kBlocked);
        if (!boundary.empty()) {
            FillInsideBoundary(values, sampleCountX, sampleCountZ, field.GetCellSize(), boundary);
        }
        // 2. 急な三角形のある枡の、4 つの角の点
        for (std::uint32_t cellZ = 0; cellZ + 1 < sampleCountZ; ++cellZ) {
            for (std::uint32_t cellX = 0; cellX + 1 < sampleCountX; ++cellX) {
                if (!(ComputeCellSlopeDegrees(field, cellX, cellZ) > rule.m_maxSlopeDegrees)) {
                    continue;
                }
                const std::size_t corner = static_cast<std::size_t>(cellZ) * sampleCountX + cellX;
                values[corner] = kBlocked;
                values[corner + 1] = kBlocked;
                values[corner + sampleCountX] = kBlocked;
                values[corner + sampleCountX + 1] = kBlocked;
            }
        }
        // 3. 深い水の中の点（水際までの距離が負の点だけ。測った範囲より遠い点と、水際の上の点は、水の外）
        if (riverField != nullptr) {
            const std::span<const float> heights = field.GetSamples();
            for (std::size_t index = 0; index < sampleCount; ++index) {
                if (riverField->m_shoreDistances[index] < 0.0f && riverField->m_waterLevels[index] - heights[index] > rule.m_maxWaterDepth) {
                    values[index] = kBlocked;
                }
            }
        }
        return TerrainValueLayer::TryCreate(std::move(values), sampleCountX, sampleCountZ, field.GetCellSize());
    }
} // namespace Engine
