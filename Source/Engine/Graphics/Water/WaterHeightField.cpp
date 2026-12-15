#include "Engine/Graphics/Water/WaterHeightField.h"

#include <algorithm>
#include <cmath>

#include "Engine/Graphics/Terrain/RiverPath.h"

namespace Engine {
    bool IsValidWaterGridDesc(const WaterGridDesc& desc) {
        return std::isfinite(desc.m_origin.x) && std::isfinite(desc.m_origin.z) && std::isfinite(desc.m_cellSize) && desc.m_cellSize > 0.0f && desc.m_width >= 2 &&
            desc.m_height >= 2 && desc.m_width <= kWaterGridMaxSize && desc.m_height <= kWaterGridMaxSize;
    }

    std::optional<float> SampleWaterSurfaceHeight(const WaterGridDesc& desc, std::span<const WaterSample> samples, float x, float z) {
        if (!IsValidWaterGridDesc(desc) || samples.size() != static_cast<std::size_t>(desc.m_width) * desc.m_height || !std::isfinite(x) || !std::isfinite(z)) {
            return std::nullopt;
        }
        const float u = (x - desc.m_origin.x) / desc.m_cellSize;
        const float v = (z - desc.m_origin.z) / desc.m_cellSize;
        if (u < 0.0f || v < 0.0f || u > static_cast<float>(desc.m_width - 1) || v > static_cast<float>(desc.m_height - 1)) {
            return std::nullopt;
        }
        // 端の点の上（u = 幅 − 1）でも、1 つ手前の枡で混ぜる
        const std::uint32_t i = std::min(static_cast<std::uint32_t>(u), desc.m_width - 2);
        const std::uint32_t j = std::min(static_cast<std::uint32_t>(v), desc.m_height - 2);
        const float fu = u - static_cast<float>(i);
        const float fv = v - static_cast<float>(j);
        const auto at = [&](std::uint32_t column, std::uint32_t row) -> const WaterSample& { return samples[static_cast<std::size_t>(row) * desc.m_width + column]; };
        const WaterSample& s00 = at(i, j);
        const WaterSample& s10 = at(i + 1, j);
        const WaterSample& s01 = at(i, j + 1);
        const WaterSample& s11 = at(i + 1, j + 1);
        if (s00.m_depth <= 0.0f || s10.m_depth <= 0.0f || s01.m_depth <= 0.0f || s11.m_depth <= 0.0f) {
            return std::nullopt;
        }
        const float bottom = s00.m_surfaceHeight + (s10.m_surfaceHeight - s00.m_surfaceHeight) * fu;
        const float top = s01.m_surfaceHeight + (s11.m_surfaceHeight - s01.m_surfaceHeight) * fu;
        return bottom + (top - bottom) * fv;
    }

    std::vector<WaterSample> MakeWaterSamplesFromRivers(const WaterGridDesc& desc, std::span<const RiverPath> rivers, const std::function<float(float x, float z)>& groundHeight,
        float flowSpeed, float foamDistance) {
        if (!IsValidWaterGridDesc(desc) || !groundHeight) {
            return {};
        }
        std::vector<WaterSample> samples(static_cast<std::size_t>(desc.m_width) * desc.m_height);
        // 水の無い点の高さは川床（9e2w の w1。WaterVS が乾いた隅をこの高さより上に置かないため。深さは 0 のまま）
        for (std::uint32_t row = 0; row < desc.m_height; ++row) {
            for (std::uint32_t column = 0; column < desc.m_width; ++column) {
                const float x = desc.m_origin.x + static_cast<float>(column) * desc.m_cellSize;
                const float z = desc.m_origin.z + static_cast<float>(row) * desc.m_cellSize;
                samples[static_cast<std::size_t>(row) * desc.m_width + column].m_surfaceHeight = groundHeight(x, z);
            }
        }
        for (const RiverPath& river : rivers) {
            // 線に沿った点ごとの水平の距離（滝の前の泡を測る）
            const std::span<const RiverPathPoint> points = river.GetPoints();
            std::vector<float> along(points.size(), 0.0f);
            for (std::size_t index = 1; index < points.size(); ++index) {
                const float dx = points[index].m_position.x - points[index - 1].m_position.x;
                const float dz = points[index].m_position.z - points[index - 1].m_position.z;
                along[index] = along[index - 1] + std::sqrt(dx * dx + dz * dz);
            }
            for (std::uint32_t row = 0; row < desc.m_height; ++row) {
                for (std::uint32_t column = 0; column < desc.m_width; ++column) {
                    const float x = desc.m_origin.x + static_cast<float>(column) * desc.m_cellSize;
                    const float z = desc.m_origin.z + static_cast<float>(row) * desc.m_cellSize;
                    const std::optional<RiverPathNearest> nearest = river.TryFindNearest(x, z);
                    if (!nearest || nearest->m_distance > nearest->m_point.m_width * 0.5f) {
                        continue;
                    }
                    const float level = nearest->m_point.m_position.y;
                    const float depth = level - groundHeight(x, z);
                    WaterSample& sample = samples[static_cast<std::size_t>(row) * desc.m_width + column];
                    if (depth <= 0.0f || depth <= sample.m_depth) {
                        continue; // 水が無いか、ほかの線の方が深い
                    }
                    sample.m_surfaceHeight = level;
                    sample.m_depth = depth;
                    sample.m_flowX = nearest->m_flowDirection.x * flowSpeed;
                    sample.m_flowZ = nearest->m_flowDirection.z * flowSpeed;
                    // 滝の区間は泡 1。滝の点のすぐ上流 foamDistance メートルは、近いほど泡を増やす
                    float foam = 0.0f;
                    if (nearest->m_point.m_isWaterfall && foamDistance > 0.0f) {
                        // 滝の区間（落ちた先の淵）: 落ち口から foamDistance で消える
                        foam = std::max(0.0f, 1.0f - (nearest->m_distanceAlong - along[nearest->m_segment]) / foamDistance);
                    }
                    for (std::size_t index = nearest->m_segment + 1; index < points.size() && foam < 1.0f; ++index) {
                        if (!points[index].m_isWaterfall) {
                            continue;
                        }
                        const float remaining = along[index] - nearest->m_distanceAlong;
                        if (foamDistance > 0.0f && remaining >= 0.0f && remaining < foamDistance) {
                            foam = std::max(foam, 1.0f - remaining / foamDistance);
                        }
                        break;
                    }
                    sample.m_foam = foam;
                }
            }
        }
        return samples;
    }
} // namespace Engine
