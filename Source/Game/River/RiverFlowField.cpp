#include "Game/River/RiverFlowField.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>

namespace {
    constexpr std::uint32_t kNoVertex = std::numeric_limits<std::uint32_t>::max();

    [[nodiscard]] std::size_t IndexOf(std::uint32_t x, std::uint32_t z) { return static_cast<std::size_t>(z) * ValleyData::kSampleCountX + x; }

    /// @brief 水の無い点の水位を、周り 8 点の水位の平均にする（周りにも水が無ければ kNoWater）。
    [[nodiscard]] float ExtendWaterLevel(const ValleyData& data, std::uint32_t x, std::uint32_t z) {
        const float own = data.m_waterLevels[IndexOf(x, z)];
        if (own != ValleyData::kNoWater) {
            return own;
        }
        float sum = 0.0f;
        int count = 0;
        const std::uint32_t minX = x == 0 ? 0 : x - 1;
        const std::uint32_t minZ = z == 0 ? 0 : z - 1;
        const std::uint32_t maxX = std::min(x + 1, ValleyData::kSampleCountX - 1);
        const std::uint32_t maxZ = std::min(z + 1, ValleyData::kSampleCountZ - 1);
        for (std::uint32_t nz = minZ; nz <= maxZ; ++nz) {
            for (std::uint32_t nx = minX; nx <= maxX; ++nx) {
                const float level = data.m_waterLevels[IndexOf(nx, nz)];
                if (level != ValleyData::kNoWater) {
                    sum += level;
                    ++count;
                }
            }
        }
        return count > 0 ? sum / static_cast<float>(count) : ValleyData::kNoWater;
    }
} // namespace

RiverFlowSample RiverFlowField::Sample(float x, float z) const {
    const float maxX = static_cast<float>(ValleyData::kSampleCountX - 1) * ValleyData::kCellSize;
    const float maxZ = static_cast<float>(ValleyData::kSampleCountZ - 1) * ValleyData::kCellSize;
    if (!(x >= 0.0f && x <= maxX && z >= 0.0f && z <= maxZ)) {
        return {};
    }
    const auto cellX = std::min(static_cast<std::uint32_t>(x / ValleyData::kCellSize), ValleyData::kSampleCountX - 2);
    const auto cellZ = std::min(static_cast<std::uint32_t>(z / ValleyData::kCellSize), ValleyData::kSampleCountZ - 2);
    const float tx = x / ValleyData::kCellSize - static_cast<float>(cellX);
    const float tz = z / ValleyData::kCellSize - static_cast<float>(cellZ);
    const std::array<std::size_t, 4> corners{ IndexOf(cellX, cellZ), IndexOf(cellX + 1, cellZ), IndexOf(cellX, cellZ + 1), IndexOf(cellX + 1, cellZ + 1) };
    const std::array<float, 4> weights{ (1.0f - tx) * (1.0f - tz), tx * (1.0f - tz), (1.0f - tx) * tz, tx * tz };
    RiverFlowSample sample;
    float total = 0.0f;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const std::size_t corner = corners[i];
        if (m_data->m_waterLevels[corner] == ValleyData::kNoWater || weights[i] <= 0.0f) {
            continue;
        }
        total += weights[i];
        sample.m_flowX += m_data->m_flowX[corner] * weights[i];
        sample.m_flowZ += m_data->m_flowZ[corner] * weights[i];
        sample.m_depth += m_data->m_flowDepth[corner] * weights[i];
        sample.m_foam += static_cast<float>(m_data->m_foam[corner]) / 255.0f * weights[i];
        sample.m_surface += m_data->m_waterLevels[corner] * weights[i];
    }
    if (total <= 0.0f) {
        return {};
    }
    sample.m_hasWater = true;
    sample.m_flowX /= total;
    sample.m_flowZ /= total;
    sample.m_depth /= total;
    sample.m_foam /= total;
    sample.m_surface /= total;
    if (m_live != nullptr) {
        const float depth = m_live->SampleDepth(x, z);
        if (depth < kLiveMinDepth) {
            return {};
        }
        const std::array<float, 2> velocity = m_live->SampleVelocity(x, z);
        sample.m_flowX = velocity[0];
        sample.m_flowZ = velocity[1];
        sample.m_depth = depth;
    }
    return sample;
}

RiverWaterGeometry BuildRiverWaterGeometry(const ValleyData& data) {
    RiverWaterGeometry geometry;
    std::vector<std::uint32_t> vertexIds(ValleyData::GetSampleCount(), kNoVertex);
    const auto vertexAt = [&](std::uint32_t x, std::uint32_t z) {
        std::uint32_t& id = vertexIds[IndexOf(x, z)];
        if (id == kNoVertex) {
            const float level = ExtendWaterLevel(data, x, z);
            id = static_cast<std::uint32_t>(geometry.m_vertices.size());
            geometry.m_vertices.push_back({ static_cast<float>(x) * ValleyData::kCellSize, level, static_cast<float>(z) * ValleyData::kCellSize,
                std::max(0.0f, level - data.m_heights[IndexOf(x, z)]) });
        }
        return id;
    };
    for (std::uint32_t z = 0; z + 1 < ValleyData::kSampleCountZ; ++z) {
        for (std::uint32_t x = 0; x + 1 < ValleyData::kSampleCountX; ++x) {
            const bool hasWater = data.m_waterLevels[IndexOf(x, z)] != ValleyData::kNoWater || data.m_waterLevels[IndexOf(x + 1, z)] != ValleyData::kNoWater ||
                                  data.m_waterLevels[IndexOf(x, z + 1)] != ValleyData::kNoWater || data.m_waterLevels[IndexOf(x + 1, z + 1)] != ValleyData::kNoWater;
            if (!hasWater) {
                continue;
            }
            const std::uint32_t a = vertexAt(x, z);
            const std::uint32_t b = vertexAt(x + 1, z);
            const std::uint32_t c = vertexAt(x, z + 1);
            const std::uint32_t d = vertexAt(x + 1, z + 1);
            // Engine は左手の座標で、表は時計回り（上から見る）
            geometry.m_indices.insert(geometry.m_indices.end(), { a, c, b, b, c, d });
        }
    }
    return geometry;
}
