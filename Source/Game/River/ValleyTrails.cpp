#include "Game/River/ValleyTrails.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <queue>
#include <utility>

#include "Game/River/ValleyNoise.h"

namespace {
    constexpr std::int32_t kCountX = static_cast<std::int32_t>(ValleyData::kSampleCountX);
    constexpr std::int32_t kCountZ = static_cast<std::int32_t>(ValleyData::kSampleCountZ);
    /// @brief 費用: 傾き（高さの差 / 距離）に掛ける重さ、水際（2 m の中）の重さ、道をくねらせるノイズの重さ。
    constexpr float kSlopeCost = 8.0f;
    constexpr float kShoreCost = 6.0f;
    constexpr float kShoreAvoidWidth = 2.0f;
    constexpr float kWanderCost = 1.5f;
    constexpr float kWanderScale = 11.0f;
    /// @brief 川の近くの行き先にする、水からの距離（m）と、森の奥の行き先にする、水からの最小の距離（m）。
    constexpr float kRiverTargetMin = 2.0f;
    constexpr float kRiverTargetMax = 4.0f;
    constexpr float kForestTargetShore = 20.0f;
    /// @brief 拠点から行き先までの最小の距離（m。近すぎる行き先を選ばない）。
    constexpr float kMinTargetDistance = 25.0f;
    /// @brief 真ん中の線をならす窓（点の数。前後）。
    constexpr std::int32_t kSmoothWindow = 3;

    [[nodiscard]] std::size_t IndexOf(std::int32_t x, std::int32_t z) { return static_cast<std::size_t>(z) * ValleyData::kSampleCountX + static_cast<std::size_t>(x); }

    /// @brief 点から線分までの距離。
    [[nodiscard]] float SegmentDistance(float px, float pz, const std::array<float, 2>& a, const std::array<float, 2>& b) {
        const float vx = b[0] - a[0];
        const float vz = b[1] - a[1];
        const float lengthSquared = vx * vx + vz * vz;
        const float t = lengthSquared > 1.0e-8f ? std::clamp(((px - a[0]) * vx + (pz - a[1]) * vz) / lengthSquared, 0.0f, 1.0f) : 0.0f;
        return std::hypot(px - (a[0] + vx * t), pz - (a[1] + vz * t));
    }
} // namespace

ValleyTrails ValleyTrails::Compute(const ValleyData& data, const WalkPosition& camp) {
    ValleyTrails trails;
    const std::size_t count = ValleyData::GetSampleCount();
    trails.m_distances.assign(count, kMaxDistance);
    if (data.m_heights.size() != count || data.m_waterLevels.size() != count || data.m_walkable.size() != count) {
        trails.m_distances.clear();
        return trails;
    }
    const auto startX = static_cast<std::int32_t>(std::lround(camp.m_x));
    const auto startZ = static_cast<std::int32_t>(std::lround(camp.m_z));
    if (startX < 0 || startZ < 0 || startX >= kCountX || startZ >= kCountZ || data.m_walkable[IndexOf(startX, startZ)] == 0) {
        return trails;
    }
    const std::vector<float> shore = ComputeValleyShoreDistances(data.m_waterLevels);
    const auto isOpen = [&data](std::int32_t x, std::int32_t z) {
        return x >= 0 && z >= 0 && x < kCountX && z < kCountZ && data.m_walkable[IndexOf(x, z)] != 0 && data.m_waterLevels[IndexOf(x, z)] == ValleyData::kNoWater;
    };

    // 拠点から、歩ける点の上の、費用の一番安い道を探す（8 方向）
    std::vector<float> cost(count, std::numeric_limits<float>::infinity());
    std::vector<std::int32_t> previous(count, -1);
    using Entry = std::pair<float, std::int32_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
    cost[IndexOf(startX, startZ)] = 0.0f;
    queue.push({ 0.0f, static_cast<std::int32_t>(IndexOf(startX, startZ)) });
    constexpr std::array<std::array<std::int32_t, 2>, 8> kSteps{ { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } } };
    while (!queue.empty()) {
        const auto [here, index] = queue.top();
        queue.pop();
        if (here > cost[static_cast<std::size_t>(index)]) {
            continue;
        }
        const std::int32_t x = index % kCountX;
        const std::int32_t z = index / kCountX;
        for (const auto& step : kSteps) {
            const std::int32_t nx = x + step[0];
            const std::int32_t nz = z + step[1];
            if (!isOpen(nx, nz)) {
                continue;
            }
            const std::size_t next = IndexOf(nx, nz);
            const float length = (step[0] != 0 && step[1] != 0) ? 1.41421356f : 1.0f;
            const float rise = std::abs(data.m_heights[next] - data.m_heights[static_cast<std::size_t>(index)]) / length;
            const float nearWater = 1.0f - std::clamp(shore[next] / kShoreAvoidWidth, 0.0f, 1.0f);
            const float wander = ValleyNoise::ValueNoise(static_cast<float>(nx), static_cast<float>(nz), kWanderScale, 61u);
            const float total = here + length * (1.0f + kSlopeCost * rise + kShoreCost * nearWater + kWanderCost * wander);
            if (total < cost[next]) {
                cost[next] = total;
                previous[next] = index;
                queue.push({ total, static_cast<std::int32_t>(next) });
            }
        }
    }

    // 行き先: 川の近く（拠点に一番近い所、一番北、一番南）と、森の奥（北と南で一番遠い所）
    std::array<std::optional<std::size_t>, kTargetCount> targets{};
    std::array<float, kTargetCount> best{};
    best.fill(-std::numeric_limits<float>::infinity());
    for (std::int32_t z = 0; z < kCountZ; ++z) {
        for (std::int32_t x = 0; x < kCountX; ++x) {
            const std::size_t index = IndexOf(x, z);
            if (!std::isfinite(cost[index])) {
                continue;
            }
            const float distance = std::hypot(static_cast<float>(x) - camp.m_x, static_cast<float>(z) - camp.m_z);
            if (distance < kMinTargetDistance) {
                continue;
            }
            const bool isRiver = shore[index] >= kRiverTargetMin && shore[index] <= kRiverTargetMax;
            const bool isForest = shore[index] >= kForestTargetShore;
            const std::array<float, kTargetCount> scores{ isRiver ? -distance : -1.0e9f, isRiver ? static_cast<float>(z) : -1.0e9f, isRiver ? -static_cast<float>(z) : -1.0e9f,
                isForest && static_cast<float>(z) > camp.m_z ? distance : -1.0e9f, isForest && static_cast<float>(z) < camp.m_z ? distance : -1.0e9f };
            for (std::size_t k = 0; k < kTargetCount; ++k) {
                if (scores[k] > -1.0e8f && scores[k] > best[k]) {
                    best[k] = scores[k];
                    targets[k] = index;
                }
            }
        }
    }

    // 行き先から拠点へ戻って道にし、ならして、距離を塗る
    for (const std::optional<std::size_t>& target : targets) {
        if (!target.has_value()) {
            continue;
        }
        std::vector<std::array<float, 2>> raw;
        for (std::int32_t index = static_cast<std::int32_t>(*target); index >= 0; index = previous[static_cast<std::size_t>(index)]) {
            raw.push_back({ static_cast<float>(index % kCountX), static_cast<float>(index / kCountX) });
        }
        std::reverse(raw.begin(), raw.end());
        std::vector<std::array<float, 2>> path(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i) {
            float sx = 0.0f;
            float sz = 0.0f;
            float weight = 0.0f;
            for (std::int32_t k = -kSmoothWindow; k <= kSmoothWindow; ++k) {
                const auto j = static_cast<std::int64_t>(i) + k;
                if (j < 0 || j >= static_cast<std::int64_t>(raw.size())) {
                    continue;
                }
                sx += raw[static_cast<std::size_t>(j)][0];
                sz += raw[static_cast<std::size_t>(j)][1];
                weight += 1.0f;
            }
            path[i] = { sx / weight, sz / weight };
        }
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            const auto minX = static_cast<std::int32_t>(std::floor(std::min(path[i][0], path[i + 1][0]) - kMaxDistance));
            const auto maxX = static_cast<std::int32_t>(std::ceil(std::max(path[i][0], path[i + 1][0]) + kMaxDistance));
            const auto minZ = static_cast<std::int32_t>(std::floor(std::min(path[i][1], path[i + 1][1]) - kMaxDistance));
            const auto maxZ = static_cast<std::int32_t>(std::ceil(std::max(path[i][1], path[i + 1][1]) + kMaxDistance));
            for (std::int32_t z = std::max(minZ, 0); z <= std::min(maxZ, kCountZ - 1); ++z) {
                for (std::int32_t x = std::max(minX, 0); x <= std::min(maxX, kCountX - 1); ++x) {
                    float& distance = trails.m_distances[IndexOf(x, z)];
                    distance = std::min(distance, SegmentDistance(static_cast<float>(x), static_cast<float>(z), path[i], path[i + 1]));
                }
            }
        }
        trails.m_paths.push_back(std::move(path));
    }
    return trails;
}

float ValleyTrails::DistanceAt(float x, float z) const {
    const auto ix = static_cast<std::int32_t>(std::lround(x));
    const auto iz = static_cast<std::int32_t>(std::lround(z));
    if (m_distances.size() != ValleyData::GetSampleCount() || ix < 0 || iz < 0 || ix >= kCountX || iz >= kCountZ) {
        return kMaxDistance;
    }
    return m_distances[IndexOf(ix, iz)];
}
