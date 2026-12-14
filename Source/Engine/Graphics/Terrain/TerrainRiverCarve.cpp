#include "Engine/Graphics/Terrain/TerrainRiverCarve.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>

#include "Engine/Graphics/Terrain/TerrainChunkMesh.h"
#include "Engine/Graphics/Terrain/TerrainHeightField.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 元の高さより上げたと数える差（メートル。丸めの差を数えない）。
        constexpr float kRaisedTolerance = 1.0e-4f;
        /// @brief 岸の水位を混ぜる重みを出すときの、u（水際からの距離 ÷ 岸の幅）の下限（水際のすぐ外で、重みが無限大にならないように）。
        constexpr double kMinBankWeightRatio = 1.0e-4;
        /// @brief TryComputeTerrainRiverField の maxDistance の最大（メートル）。
        constexpr float kMaxFieldDistance = 10000.0f;

        /// @brief 点の番号の範囲（両端を含む）。
        struct SampleRange final {
            std::uint32_t m_firstX = 0;
            std::uint32_t m_lastX = 0;
            std::uint32_t m_firstZ = 0;
            std::uint32_t m_lastZ = 0;
        };

        /// @brief 彫るときに、点ごとに集める値（川の線がかかる範囲の点だけ持つ）。
        struct CarveSample final {
            double m_weightedLevelSum = 0.0;                           ///< 岸: 重み × 水位の和
            double m_weightSum = 0.0;                                  ///< 岸: 重みの和
            float m_minBed = std::numeric_limits<float>::infinity(); ///< 水面の幅の中: 川床の最小（どの区間の中でもなければ +inf）
            float m_minBankRatio = 1.0f;                               ///< 岸: u（水際からの距離 ÷ 岸の幅）の最小（1 なら、どの区間の岸でもない）
        };

        /// @brief 点の数と枡の大きさが、TerrainHeightField の範囲に入っているか（入っていなければ Error を出す）。
        [[nodiscard]] bool IsValidGrid(std::uint32_t sampleCountX, std::uint32_t sampleCountZ, float cellSize) {
            const bool isValid = sampleCountX >= TerrainHeightField::kMinSampleCount && sampleCountX <= TerrainHeightField::kMaxSampleCount &&
                                 sampleCountZ >= TerrainHeightField::kMinSampleCount && sampleCountZ <= TerrainHeightField::kMaxSampleCount && std::isfinite(cellSize) &&
                                 cellSize > 0.0f && cellSize <= TerrainHeightField::kMaxCellSize;
            if (!isValid) {
                ENGINE_LOG_ERROR(std::format("failed: terrain river grid ({} x {} samples, cell size {}) is out of range.", sampleCountX, sampleCountZ, cellSize));
            }
            return isValid;
        }

        /// @brief 1 つの軸で、low〜high（メートル）に入る点の番号の範囲（outFirst〜outLast）。入る点が無ければ false（出力は変えない）。
        [[nodiscard]] bool TryComputeAxisRange(float low, float high, float cellSize, std::uint32_t sampleCount, std::uint32_t& outFirst, std::uint32_t& outLast) {
            const float lastIndex = static_cast<float>(sampleCount - 1);
            const float firstValue = std::ceil(low / cellSize);
            const float lastValue = std::floor(high / cellSize);
            if (!(firstValue <= lastValue) || lastValue < 0.0f || firstValue > lastIndex) {
                return false; // NaN もここで外れる
            }
            outFirst = static_cast<std::uint32_t>(std::max(firstValue, 0.0f));
            outLast = static_cast<std::uint32_t>(std::min(lastValue, lastIndex));
            return true;
        }

        /// @brief 区間から「幅の半分 + 届く距離」までに入る点の範囲（届く距離は、fixedReach があればその値、無ければ岸の幅）。入る点が無ければ std::nullopt。
        [[nodiscard]] std::optional<SampleRange> TryComputeSegmentRange(const RiverPath& river, std::size_t segment, std::optional<float> fixedReach, std::uint32_t sampleCountX,
            std::uint32_t sampleCountZ, float cellSize) {
            // 幅と岸の幅は区間の中で線形なので、両端の大きい方で足りる（滝の区間は、どちらも下流の点の値）
            const RiverPathPoint from = river.Evaluate(segment, 0.0f);
            const RiverPathPoint to = river.Evaluate(segment, 1.0f);
            const auto reachOf = [&fixedReach](const RiverPathPoint& point) { return point.m_width * 0.5f + (fixedReach ? *fixedReach : point.m_bankWidth); };
            const float reach = std::max(reachOf(from), reachOf(to));
            SampleRange range;
            if (!TryComputeAxisRange(std::min(from.m_position.x, to.m_position.x) - reach, std::max(from.m_position.x, to.m_position.x) + reach, cellSize, sampleCountX,
                    range.m_firstX, range.m_lastX) ||
                !TryComputeAxisRange(std::min(from.m_position.z, to.m_position.z) - reach, std::max(from.m_position.z, to.m_position.z) + reach, cellSize, sampleCountZ,
                    range.m_firstZ, range.m_lastZ)) {
                return std::nullopt;
            }
            return range;
        }

        /// @brief range の中の点ごとに、区間までの水平の距離と、区間の上の一番近い点の値を渡す（visit(x, z, 距離, 値)）。
        /// @note  区間の端は、端の点からの距離（丸い端）。滝の区間の上流の端だけは、区間に垂直な線で切り、それより上流の点は渡さない。
        template <class Visitor> void VisitSegmentSamples(const RiverPath& river, std::size_t segment, const SampleRange& range, float cellSize, const Visitor& visit) {
            const std::span<const RiverPathPoint> points = river.GetPoints();
            const Vector3& from = points[segment].m_position;
            const Vector3& to = points[segment + 1].m_position;
            const float alongX = to.x - from.x;
            const float alongZ = to.z - from.z;
            const float lengthSquared = alongX * alongX + alongZ * alongZ; // 0 より大きい（RiverPath::TryCreate が確かめた）
            const bool isWaterfall = points[segment].m_isWaterfall;
            for (std::uint32_t z = range.m_firstZ; z <= range.m_lastZ; ++z) {
                const float pointZ = static_cast<float>(z) * cellSize;
                for (std::uint32_t x = range.m_firstX; x <= range.m_lastX; ++x) {
                    const float pointX = static_cast<float>(x) * cellSize;
                    const float rawT = ((pointX - from.x) * alongX + (pointZ - from.z) * alongZ) / lengthSquared;
                    if (isWaterfall && rawT < 0.0f) {
                        continue; // 滝の落ち口より上流は、滝つぼの値にしない
                    }
                    const float t = std::clamp(rawT, 0.0f, 1.0f);
                    const float offsetX = pointX - (from.x + alongX * t);
                    const float offsetZ = pointZ - (from.z + alongZ * t);
                    visit(x, z, std::sqrt(offsetX * offsetX + offsetZ * offsetZ), river.Evaluate(segment, t));
                }
            }
        }

        /// @brief 水面の幅の中の点の川床の高さ（中心で 水位 − 深さ、水際でちょうど水位）。
        [[nodiscard]] float ComputeBedHeight(const RiverPathPoint& value, float distance, float halfWidth) {
            const float ratio = distance / halfWidth;
            return value.m_position.y - value.m_depth * (1.0f - ratio * ratio);
        }
    } // namespace

    std::optional<TerrainRiverCarveStats> TryCarveTerrainRivers(std::span<float> heights, std::uint32_t sampleCountX, std::uint32_t sampleCountZ, float cellSize,
        std::span<const RiverPath> rivers) {
        if (!IsValidGrid(sampleCountX, sampleCountZ, cellSize)) {
            return std::nullopt;
        }
        if (heights.size() != static_cast<std::size_t>(sampleCountX) * sampleCountZ) {
            ENGINE_LOG_ERROR(std::format("failed: terrain river carve got {} heights for {} x {} samples.", heights.size(), sampleCountX, sampleCountZ));
            return std::nullopt;
        }
        // 川の線がかかる範囲（全部の区間の範囲を包む四角）
        bool hasBounds = false;
        SampleRange bounds;
        for (const RiverPath& river : rivers) {
            for (std::size_t segment = 0; segment < river.GetSegmentCount(); ++segment) {
                const std::optional<SampleRange> range = TryComputeSegmentRange(river, segment, std::nullopt, sampleCountX, sampleCountZ, cellSize);
                if (!range) {
                    continue;
                }
                if (!hasBounds) {
                    bounds = *range;
                    hasBounds = true;
                    continue;
                }
                bounds.m_firstX = std::min(bounds.m_firstX, range->m_firstX);
                bounds.m_lastX = std::max(bounds.m_lastX, range->m_lastX);
                bounds.m_firstZ = std::min(bounds.m_firstZ, range->m_firstZ);
                bounds.m_lastZ = std::max(bounds.m_lastZ, range->m_lastZ);
            }
        }
        TerrainRiverCarveStats stats;
        if (!hasBounds) {
            return stats; // 川が無いか、全部が地形の外
        }
        // 1. 区間ごとに、川床の最小と、岸の水位の重みつきの和を集める（元の高さは、全部を集め終わるまで変えない）
        const std::size_t boundsWidth = static_cast<std::size_t>(bounds.m_lastX - bounds.m_firstX) + 1;
        const std::size_t boundsHeight = static_cast<std::size_t>(bounds.m_lastZ - bounds.m_firstZ) + 1;
        std::vector<CarveSample> samples(boundsWidth * boundsHeight);
        for (const RiverPath& river : rivers) {
            for (std::size_t segment = 0; segment < river.GetSegmentCount(); ++segment) {
                const std::optional<SampleRange> range = TryComputeSegmentRange(river, segment, std::nullopt, sampleCountX, sampleCountZ, cellSize);
                if (!range) {
                    continue;
                }
                VisitSegmentSamples(river, segment, *range, cellSize, [&](std::uint32_t x, std::uint32_t z, float distance, const RiverPathPoint& value) {
                    CarveSample& sample = samples[static_cast<std::size_t>(z - bounds.m_firstZ) * boundsWidth + (x - bounds.m_firstX)];
                    const float halfWidth = value.m_width * 0.5f;
                    if (distance <= halfWidth) {
                        sample.m_minBed = std::min(sample.m_minBed, ComputeBedHeight(value, distance, halfWidth));
                        return;
                    }
                    const float fromShore = distance - halfWidth;
                    if (!(fromShore < value.m_bankWidth)) {
                        return; // 岸の外（岸の幅が 0 の区間も、ここで外れる）
                    }
                    // 水際に近い区間ほど重い（u → 0 で重みが大きくなり、水際では、その区間の水位にそろう）
                    const double ratio = static_cast<double>(fromShore) / value.m_bankWidth;
                    const double weightRatio = std::max(ratio, kMinBankWeightRatio);
                    const double weight = (1.0 - weightRatio) * (1.0 - weightRatio) / (weightRatio * weightRatio);
                    sample.m_weightedLevelSum += weight * value.m_position.y;
                    sample.m_weightSum += weight;
                    sample.m_minBankRatio = std::min(sample.m_minBankRatio, static_cast<float>(ratio));
                });
            }
        }
        // 2. 高さを書く（水面の幅の中は川床。岸は、元の高さと水位を混ぜる）
        for (std::uint32_t z = bounds.m_firstZ; z <= bounds.m_lastZ; ++z) {
            for (std::uint32_t x = bounds.m_firstX; x <= bounds.m_lastX; ++x) {
                const CarveSample& sample = samples[static_cast<std::size_t>(z - bounds.m_firstZ) * boundsWidth + (x - bounds.m_firstX)];
                float& height = heights[static_cast<std::size_t>(z) * sampleCountX + x];
                float carved = height;
                if (sample.m_minBed != std::numeric_limits<float>::infinity()) {
                    carved = sample.m_minBed;
                    ++stats.m_bedSampleCount;
                }
                else if (sample.m_weightSum > 0.0) {
                    const auto level = static_cast<float>(sample.m_weightedLevelSum / sample.m_weightSum);
                    const float keep = 1.0f - sample.m_minBankRatio;
                    carved = height + keep * keep * (level - height);
                    ++stats.m_bankSampleCount;
                }
                else {
                    continue;
                }
                if (carved > height + kRaisedTolerance) {
                    ++stats.m_raisedSampleCount;
                }
                height = carved;
            }
        }
        return stats;
    }

    std::optional<TerrainRiverField> TryComputeTerrainRiverField(std::uint32_t sampleCountX, std::uint32_t sampleCountZ, float cellSize, std::span<const RiverPath> rivers,
        float maxDistance) {
        if (!IsValidGrid(sampleCountX, sampleCountZ, cellSize)) {
            return std::nullopt;
        }
        if (!std::isfinite(maxDistance) || maxDistance < 0.0f || maxDistance > kMaxFieldDistance) {
            ENGINE_LOG_ERROR(std::format("failed: terrain river field max distance {} is out of range (0 to {}).", maxDistance, kMaxFieldDistance));
            return std::nullopt;
        }
        const std::size_t sampleCount = static_cast<std::size_t>(sampleCountX) * sampleCountZ;
        TerrainRiverField field;
        field.m_sampleCountX = sampleCountX;
        field.m_sampleCountZ = sampleCountZ;
        field.m_maxDistance = maxDistance;
        field.m_shoreDistances.assign(sampleCount, maxDistance);
        field.m_waterLevels.assign(sampleCount, 0.0f);
        // 水面の幅の中の点の、川床の最小（水位を取る区間を、TryCarveTerrainRivers が川床に選ぶ区間と同じにする）
        std::vector<float> minBeds(sampleCount, std::numeric_limits<float>::infinity());
        for (const RiverPath& river : rivers) {
            for (std::size_t segment = 0; segment < river.GetSegmentCount(); ++segment) {
                const std::optional<SampleRange> range = TryComputeSegmentRange(river, segment, maxDistance, sampleCountX, sampleCountZ, cellSize);
                if (!range) {
                    continue;
                }
                VisitSegmentSamples(river, segment, *range, cellSize, [&](std::uint32_t x, std::uint32_t z, float distance, const RiverPathPoint& value) {
                    const std::size_t index = static_cast<std::size_t>(z) * sampleCountX + x;
                    const float halfWidth = value.m_width * 0.5f;
                    const float shoreDistance = distance - halfWidth;
                    if (distance <= halfWidth) {
                        const float bed = ComputeBedHeight(value, distance, halfWidth);
                        if (bed < minBeds[index]) {
                            minBeds[index] = bed;
                            field.m_waterLevels[index] = value.m_position.y;
                        }
                        field.m_shoreDistances[index] = std::min(field.m_shoreDistances[index], shoreDistance);
                        return;
                    }
                    if (shoreDistance < field.m_shoreDistances[index]) {
                        field.m_shoreDistances[index] = shoreDistance;
                        if (minBeds[index] == std::numeric_limits<float>::infinity()) {
                            field.m_waterLevels[index] = value.m_position.y; // 水の外の点は、一番近い水際の川の水位
                        }
                    }
                });
            }
        }
        return field;
    }

    std::vector<std::uint8_t> ComputeTerrainRiverChunkMaxLods(const TerrainRiverField& field, float shoreDistance, std::uint32_t riverMaxLod, std::uint32_t chunkCellCount) {
        if (!IsValidTerrainChunkCellCount(chunkCellCount)) {
            ENGINE_LOG_ERROR(std::format("failed: terrain chunk cell count {} is not valid (a multiple of {} between {} and {}).", chunkCellCount, kTerrainMinChunkCellCount,
                kTerrainMinChunkCellCount, kTerrainMaxChunkCellCount));
            return {};
        }
        const std::size_t sampleCount = static_cast<std::size_t>(field.m_sampleCountX) * field.m_sampleCountZ;
        if (field.m_sampleCountX < TerrainHeightField::kMinSampleCount || field.m_sampleCountZ < TerrainHeightField::kMinSampleCount ||
            field.m_shoreDistances.size() != sampleCount) {
            ENGINE_LOG_ERROR(std::format("failed: terrain river field ({} x {} samples, {} distances) is not valid.", field.m_sampleCountX, field.m_sampleCountZ,
                field.m_shoreDistances.size()));
            return {};
        }
        const std::uint32_t cellCountX = field.m_sampleCountX - 1;
        const std::uint32_t cellCountZ = field.m_sampleCountZ - 1;
        const std::uint32_t chunkCountX = (cellCountX + chunkCellCount - 1) / chunkCellCount;
        const std::uint32_t chunkCountZ = (cellCountZ + chunkCellCount - 1) / chunkCellCount;
        const auto coarsest = static_cast<std::uint8_t>(kTerrainLodCount - 1);
        const auto riverLod = static_cast<std::uint8_t>(std::min<std::uint32_t>(riverMaxLod, coarsest));
        std::vector<std::uint8_t> maxLods(static_cast<std::size_t>(chunkCountX) * chunkCountZ, coarsest);
        for (std::uint32_t chunkZ = 0; chunkZ < chunkCountZ; ++chunkZ) {
            for (std::uint32_t chunkX = 0; chunkX < chunkCountX; ++chunkX) {
                // 塊の点（隣の塊と分け合う縁の点も入れる）
                const std::uint32_t firstX = chunkX * chunkCellCount;
                const std::uint32_t firstZ = chunkZ * chunkCellCount;
                const std::uint32_t lastX = std::min(firstX + chunkCellCount, cellCountX);
                const std::uint32_t lastZ = std::min(firstZ + chunkCellCount, cellCountZ);
                bool isRiverChunk = false;
                for (std::uint32_t z = firstZ; z <= lastZ && !isRiverChunk; ++z) {
                    for (std::uint32_t x = firstX; x <= lastX; ++x) {
                        const float distance = field.m_shoreDistances[static_cast<std::size_t>(z) * field.m_sampleCountX + x];
                        // 水の中の点（負）はいつも数える。外の点は、測った範囲の中（距離が m_maxDistance より小さい）で、shoreDistance 以下の物だけ
                        // （測った範囲より遠い点は、距離が m_maxDistance のままなので数えない）
                        if (distance < 0.0f || (distance <= shoreDistance && distance < field.m_maxDistance)) {
                            isRiverChunk = true;
                            break;
                        }
                    }
                }
                if (isRiverChunk) {
                    maxLods[static_cast<std::size_t>(chunkZ) * chunkCountX + chunkX] = riverLod;
                }
            }
        }
        return maxLods;
    }
} // namespace Engine
