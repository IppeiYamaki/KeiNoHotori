#include "Engine/Graphics/Vegetation/VegetationScatter.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>

#include "Engine/Graphics/Procedural/ProceduralRandom.h"
#include "Engine/Graphics/Terrain/TerrainHeightField.h"
#include "Engine/Graphics/Terrain/TerrainRiverCarve.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief 候補の升の数の最大（2^24。これより多い範囲は、分けて呼ぶ）。
        constexpr std::uint64_t kMaxCandidateCount = std::uint64_t{ 1 } << 24;
        /// @brief 候補の点を、升の縁からあける割合（隣の升の点との間が、升の 2 割より近くならない）。
        constexpr float kCellMargin = 0.1f;
        /// @brief 足元の接地で地面を測る、足元の周りの点の数（60 度ごと。m_footprintRadius）。
        constexpr int kFootprintSamples = 6;
        /// @brief 群れの中と外を分ける、むらの値の境（0〜1 のむらの値が、下の値以下なら外、上の値以上なら中。間はなだらか）。
        constexpr float kClusterLow = 0.35f;
        constexpr float kClusterHigh = 0.65f;
        /// @brief 群れの大きさの最小（メートル。0 はむらなしの印なので別）。
        constexpr float kMinClusterScale = 0.01f;
        /// @brief 升の番号と、群れのむらの格子の番号を混ぜる数（自作の乱数の種を作る。奇数の定数）。
        constexpr std::uint32_t kHashStepX = 0x9E3779B9u;
        constexpr std::uint32_t kHashStepZ = 0x85EBCA6Bu;
        constexpr std::uint32_t kClusterSeedOffset = 0x5BD1E995u;

        /// @brief 0〜1 の値を、両端で傾き 0 になめらかにする（3t² − 2t³）。
        [[nodiscard]] float Smooth(float t) { return t * t * (3.0f - 2.0f * t); }

        /// @brief 種と、2 つの番号から、32 ビットの値を作る。
        [[nodiscard]] std::uint32_t HashCell(std::uint32_t seed, std::uint32_t x, std::uint32_t z) {
            return ProceduralRandom::Hash(ProceduralRandom::Hash(ProceduralRandom::Hash(seed) + x * kHashStepX) + z * kHashStepZ);
        }

        /// @brief 決まりの値の誤り（無ければ nullptr）。
        [[nodiscard]] const char* FindRuleError(const VegetationScatterRule& rule) {
            if (!std::isfinite(rule.m_density) || !(rule.m_density > 0.0f) || rule.m_density > VegetationScatterRule::kMaxDensity) {
                return "the density must be above 0 and at most 16 per square meter";
            }
            if (!(rule.m_minSlopeDegrees >= 0.0f) || !(rule.m_maxSlopeDegrees <= 90.0f) || !(rule.m_minSlopeDegrees <= rule.m_maxSlopeDegrees)) {
                return "the slope range must be within 0 to 90 degrees, minimum first";
            }
            if (!(rule.m_minHeight <= rule.m_maxHeight) || !(rule.m_minShoreDistance <= rule.m_maxShoreDistance)) {
                return "the height range and the shore distance range must not be NaN, minimum first";
            }
            if (!(rule.m_edgeFalloff >= 0.0f) || !(rule.m_edgeFalloff <= 1.0f)) {
                return "the edge falloff must be 0 to 1";
            }
            // 群れの大きさは 0（むらなし）か、1 cm 以上（むらの格子の番号が 32 ビットに収まるように）
            if (!std::isfinite(rule.m_clusterScale) || rule.m_clusterScale < 0.0f || (rule.m_clusterScale > 0.0f && rule.m_clusterScale < kMinClusterScale) ||
                !(rule.m_clusterStrength >= 0.0f) || !(rule.m_clusterStrength <= 1.0f)) {
                return "the cluster scale must be 0 or at least 0.01 and the cluster strength must be 0 to 1";
            }
            if (!std::isfinite(rule.m_maxScale) || !(rule.m_minScale > 0.0f) || !(rule.m_minScale <= rule.m_maxScale)) {
                return "the scale range must be above 0 and finite, minimum first";
            }
            if (!(rule.m_minAge >= 0.0f) || !(rule.m_maxAge <= 1.0f) || !(rule.m_minAge <= rule.m_maxAge)) {
                return "the age range must be within 0 to 1, minimum first";
            }
            if (!std::isfinite(rule.m_sinkDepth) || rule.m_sinkDepth < 0.0f) {
                return "the sink depth must be 0 or more";
            }
            if (!std::isfinite(rule.m_footprintRadius) || rule.m_footprintRadius < 0.0f) {
                return "the footprint radius must be 0 or more";
            }
            if (!(rule.m_groundAlignment >= 0.0f) || !(rule.m_groundAlignment <= 1.0f)) {
                return "the ground alignment must be 0 to 1";
            }
            if (rule.m_variantCount < 1 || rule.m_variantCount > VegetationScatterRule::kMaxVariantCount) {
                return "the variant count must be 1 to 256";
            }
            if (!(rule.m_minX <= rule.m_maxX) || !(rule.m_minZ <= rule.m_maxZ)) {
                return "the area must not be NaN, minimum first";
            }
            return nullptr;
        }

        /// @brief 足元の接地で下げる高さ（m_footprintRadius が 0 なら 0）。足元の周りの 6 点で、置く面（水平と地面の接する面を m_groundAlignment で混ぜた面）の
        ///        高さから地面の高さを引いた差のうち、いちばん大きい正の値。地形の外の点は見ない。
        [[nodiscard]] float ComputeFootprintDrop(const TerrainHeightField& field, const VegetationScatterRule& rule, float x, float z, float height, const Vector3& normal,
            float scale) {
            if (rule.m_footprintRadius <= 0.0f || normal.y <= 0.0f) {
                return 0.0f;
            }
            const float radius = rule.m_footprintRadius * scale;
            float drop = 0.0f;
            for (int k = 0; k < kFootprintSamples; ++k) {
                const float angle = static_cast<float>(k) * (2.0f * Math::kPi / static_cast<float>(kFootprintSamples));
                const float dx = radius * std::cos(angle);
                const float dz = radius * std::sin(angle);
                const std::optional<float> ground = field.TryGetHeight(x + dx, z + dz);
                if (!ground) {
                    continue;
                }
                // 接する面の高さのずれ（法線 n の面で、xz が (dx, dz) ずれた所の y の差は −(n.x dx + n.z dz) ÷ n.y）を、沿わせる度合いで混ぜる
                const float planeHeight = height - rule.m_groundAlignment * (normal.x * dx + normal.z * dz) / normal.y;
                drop = std::max(drop, planeHeight - *ground);
            }
            return drop;
        }

        /// @brief 範囲の端から内側へ、密度を 0 から 1 に上げる幅（範囲の幅 × 割合 ÷ 2。範囲の幅が無限なら 0 = 落とさない）。
        [[nodiscard]] float ComputeFadeWidth(float minValue, float maxValue, float falloff) {
            const float width = maxValue - minValue;
            return std::isfinite(width) ? width * falloff * 0.5f : 0.0f;
        }

        /// @brief 値が範囲の中なら 1（端の近くは 0〜1）、外か NaN なら 0。fadeAtMin と fadeAtMax は、その端から内側へ重みを上げる幅（0 なら、端までずっと 1）。
        [[nodiscard]] float ComputeRangeWeight(float value, float minValue, float maxValue, float fadeAtMin, float fadeAtMax) {
            if (!(value >= minValue && value <= maxValue)) {
                return 0.0f;
            }
            float weight = 1.0f;
            if (fadeAtMin > 0.0f) {
                weight = std::min(weight, Smooth(std::clamp((value - minValue) / fadeAtMin, 0.0f, 1.0f)));
            }
            if (fadeAtMax > 0.0f) {
                weight = std::min(weight, Smooth(std::clamp((maxValue - value) / fadeAtMax, 0.0f, 1.0f)));
            }
            return weight;
        }

        /// @brief 群れのむら（0〜1。scale メートルの格子の点ごとの乱数を、なめらかに補う）。x と z は 0 以上。
        [[nodiscard]] float SampleClusterNoise(std::uint32_t seed, float x, float z, float scale) {
            const float gridX = x / scale;
            const float gridZ = z / scale;
            const float floorX = std::floor(gridX);
            const float floorZ = std::floor(gridZ);
            const auto cellX = static_cast<std::uint32_t>(floorX);
            const auto cellZ = static_cast<std::uint32_t>(floorZ);
            const float u = Smooth(gridX - floorX);
            const float v = Smooth(gridZ - floorZ);
            const auto latticeValue = [seed](std::uint32_t latticeX, std::uint32_t latticeZ) {
                return static_cast<float>(HashCell(seed + kClusterSeedOffset, latticeX, latticeZ) >> 8u) * (1.0f / 16777216.0f);
            };
            const float lowRow = Math::Lerp(latticeValue(cellX, cellZ), latticeValue(cellX + 1, cellZ), u);
            const float highRow = Math::Lerp(latticeValue(cellX, cellZ + 1), latticeValue(cellX + 1, cellZ + 1), u);
            return Math::Lerp(lowRow, highRow, v);
        }

        /// @brief 地形のローカルの (x, z) の、水際までの距離（川の値の周りの 4 点を双線形に補う。x と z は地形の中）。
        [[nodiscard]] float SampleShoreDistance(const TerrainRiverField& riverField, float cellSize, float x, float z) {
            const float gridX = x / cellSize;
            const float gridZ = z / cellSize;
            const std::uint32_t cellX = std::min(static_cast<std::uint32_t>(gridX), riverField.m_sampleCountX - 2);
            const std::uint32_t cellZ = std::min(static_cast<std::uint32_t>(gridZ), riverField.m_sampleCountZ - 2);
            const float u = std::clamp(gridX - static_cast<float>(cellX), 0.0f, 1.0f);
            const float v = std::clamp(gridZ - static_cast<float>(cellZ), 0.0f, 1.0f);
            const auto at = [&riverField](std::uint32_t sampleX, std::uint32_t sampleZ) {
                return riverField.m_shoreDistances[static_cast<std::size_t>(sampleZ) * riverField.m_sampleCountX + sampleX];
            };
            const float lowRow = Math::Lerp(at(cellX, cellZ), at(cellX + 1, cellZ), u);
            const float highRow = Math::Lerp(at(cellX, cellZ + 1), at(cellX + 1, cellZ + 1), u);
            return Math::Lerp(lowRow, highRow, v);
        }
    } // namespace

    std::optional<std::vector<VegetationInstance>> TryScatterVegetation(const TerrainHeightField& field, const TerrainRiverField* riverField,
        const VegetationScatterRule& rule) {
        if (const char* error = FindRuleError(rule); error != nullptr) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation scatter rule is not valid ({}).", error));
            return std::nullopt;
        }
        if (riverField != nullptr) {
            const std::size_t sampleCount = static_cast<std::size_t>(field.GetSampleCountX()) * field.GetSampleCountZ();
            if (riverField->m_sampleCountX != field.GetSampleCountX() || riverField->m_sampleCountZ != field.GetSampleCountZ() ||
                riverField->m_shoreDistances.size() != sampleCount) {
                ENGINE_LOG_ERROR(std::format("failed: vegetation scatter river field ({} x {} samples, {} distances) does not match the terrain ({} x {} samples).",
                    riverField->m_sampleCountX, riverField->m_sampleCountZ, riverField->m_shoreDistances.size(), field.GetSampleCountX(), field.GetSampleCountZ()));
                return std::nullopt;
            }
            // 測った範囲より遠い点の距離は、測った範囲の値になっている。決まりの範囲がそこまで届いていると、遠い点を取り違える
            if (rule.m_minShoreDistance > riverField->m_maxDistance || (std::isfinite(rule.m_maxShoreDistance) && rule.m_maxShoreDistance > riverField->m_maxDistance)) {
                ENGINE_LOG_ERROR(std::format("failed: vegetation scatter rule needs shore distances {} to {}, but the river field was measured only up to {}.",
                    rule.m_minShoreDistance, rule.m_maxShoreDistance, riverField->m_maxDistance));
                return std::nullopt;
            }
        }
        std::vector<VegetationInstance> instances;
        // 置く範囲（地形の中に収める。最大は含まない）
        const float minX = std::max(rule.m_minX, 0.0f);
        const float minZ = std::max(rule.m_minZ, 0.0f);
        const float endX = std::min(rule.m_maxX, field.GetSizeX());
        const float endZ = std::min(rule.m_maxZ, field.GetSizeZ());
        if (!(minX <= endX) || !(minZ <= endZ)) {
            return instances; // 範囲が地形の外
        }
        // 升（1 つの升に候補が 1 つ。升の番号は地形の原点からの絶対の番号なので、範囲を分けて呼んでも同じ点になる）
        const float spacing = 1.0f / std::sqrt(rule.m_density);
        const auto firstCellX = static_cast<std::uint64_t>(std::floor(minX / spacing));
        const auto firstCellZ = static_cast<std::uint64_t>(std::floor(minZ / spacing));
        const auto lastCellX = static_cast<std::uint64_t>(std::floor(endX / spacing));
        const auto lastCellZ = static_cast<std::uint64_t>(std::floor(endZ / spacing));
        const std::uint64_t candidateCount = (lastCellX - firstCellX + 1) * (lastCellZ - firstCellZ + 1);
        if (candidateCount > kMaxCandidateCount) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation scatter would test {} candidates (the maximum is {}); use a lower density or a smaller area.", candidateCount,
                kMaxCandidateCount));
            return std::nullopt;
        }
        const float slopeFade = ComputeFadeWidth(rule.m_minSlopeDegrees, rule.m_maxSlopeDegrees, rule.m_edgeFalloff);
        const float heightFade = ComputeFadeWidth(rule.m_minHeight, rule.m_maxHeight, rule.m_edgeFalloff);
        const float shoreFade = ComputeFadeWidth(rule.m_minShoreDistance, rule.m_maxShoreDistance, rule.m_edgeFalloff);
        const bool hasClusters = rule.m_clusterScale > 0.0f && rule.m_clusterStrength > 0.0f;
        for (std::uint64_t cellZ = firstCellZ; cellZ <= lastCellZ; ++cellZ) {
            for (std::uint64_t cellX = firstCellX; cellX <= lastCellX; ++cellX) {
                // 升ごとの乱数（引く順は、位置 x・z、置くかの値、向き、大きさ、年齢、変種、色のゆらぎ、風の位相）
                ProceduralRandom random(HashCell(rule.m_seed, static_cast<std::uint32_t>(cellX), static_cast<std::uint32_t>(cellZ)), 0);
                const float jitterX = static_cast<float>(random.NextUnit());
                const float jitterZ = static_cast<float>(random.NextUnit());
                const auto chance = static_cast<float>(random.NextUnit());
                const float x = (static_cast<float>(cellX) + kCellMargin + (1.0f - 2.0f * kCellMargin) * jitterX) * spacing;
                const float z = (static_cast<float>(cellZ) + kCellMargin + (1.0f - 2.0f * kCellMargin) * jitterZ) * spacing;
                if (!(x >= minX && x < rule.m_maxX && z >= minZ && z < rule.m_maxZ)) {
                    continue;
                }
                const std::optional<float> height = field.TryGetHeight(x, z);
                const std::optional<Vector3> normal = field.TryGetNormal(x, z);
                if (!height || !normal) {
                    continue; // 地形の外
                }
                float weight = ComputeRangeWeight(*height, rule.m_minHeight, rule.m_maxHeight, heightFade, heightFade);
                if (weight > 0.0f) {
                    // 傾きの 0 度と 90 度の端は、範囲の端でなく、傾きそのものの端なので落とさない
                    const float slopeDegrees = Math::ToDegrees(std::acos(std::clamp(normal->y, -1.0f, 1.0f)));
                    weight *= ComputeRangeWeight(slopeDegrees, rule.m_minSlopeDegrees, rule.m_maxSlopeDegrees, rule.m_minSlopeDegrees > 0.0f ? slopeFade : 0.0f,
                        rule.m_maxSlopeDegrees < 90.0f ? slopeFade : 0.0f);
                }
                if (weight > 0.0f && riverField != nullptr) {
                    weight *= ComputeRangeWeight(SampleShoreDistance(*riverField, field.GetCellSize(), x, z), rule.m_minShoreDistance, rule.m_maxShoreDistance, shoreFade,
                        shoreFade);
                }
                if (weight > 0.0f && hasClusters) {
                    const float noise = SampleClusterNoise(rule.m_seed, x, z, rule.m_clusterScale);
                    const float inside = Smooth(std::clamp((noise - kClusterLow) / (kClusterHigh - kClusterLow), 0.0f, 1.0f));
                    weight *= 1.0f - rule.m_clusterStrength + rule.m_clusterStrength * inside;
                }
                if (!(chance < weight)) {
                    continue;
                }
                VegetationInstance instance;
                instance.m_yaw = static_cast<float>(random.NextUnit()) * 2.0f * Math::kPi;
                instance.m_scale = Math::Lerp(rule.m_minScale, rule.m_maxScale, static_cast<float>(random.NextUnit()));
                instance.m_age = Math::Lerp(rule.m_minAge, rule.m_maxAge, static_cast<float>(random.NextUnit()));
                VegetationInstanceExtras extras;
                extras.m_variant = static_cast<std::uint32_t>(random.NextInt(static_cast<int>(rule.m_variantCount)));
                extras.m_colorVariation = static_cast<float>(random.NextSigned());
                extras.m_windPhase = static_cast<float>(random.NextUnit());
                instance.m_packed = PackVegetationInstanceExtras(extras);
                if (rule.m_groundAlignment > 0.0f) {
                    // 上向きの軸は、まっすぐ上と地面の法線を混ぜた向き（長さは、詰めるときに 1 に直る）。0 のときは詰めない（まっすぐ = 0 のまま）
                    VegetationInstanceBurnAndTilt tilt;
                    tilt.m_up = Vector3(normal->x * rule.m_groundAlignment, 1.0f + (normal->y - 1.0f) * rule.m_groundAlignment, normal->z * rule.m_groundAlignment);
                    instance.m_burnAndTilt = PackVegetationInstanceBurnAndTilt(tilt);
                }
                instance.m_position = Vector3(x, *height - rule.m_sinkDepth * instance.m_scale - ComputeFootprintDrop(field, rule, x, z, *height, *normal, instance.m_scale), z);
                instances.push_back(instance);
            }
        }
        if (instances.size() > VegetationInstanceTable::kMaxInstances) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation scatter made {} instances (the maximum for one type is {}); use a lower density or a smaller area.",
                instances.size(), VegetationInstanceTable::kMaxInstances));
            return std::nullopt;
        }
        return instances;
    }
} // namespace Engine
