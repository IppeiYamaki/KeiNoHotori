#include "Game/River/RiverSoundSpots.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace {
    [[nodiscard]] float SmoothStep(float edge0, float edge1, float value) {
        const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    /// @brief 置き場所の候補（枡とやかましさ）。
    struct Candidate final {
        std::size_t m_index = 0;
        float m_loudness = 0.0f;
    };
} // namespace

namespace RiverSoundSpots {
    float ComputeLoudness(float flowSpeed, float depth) {
        if (!std::isfinite(flowSpeed) || !std::isfinite(depth)) {
            return 0.0f;
        }
        const float fast = SmoothStep(kQuietFlow, kLoudFlow, flowSpeed);
        const float deep = SmoothStep(kShallowDepth, kDeepDepth, depth);
        return fast * (1.0f - 0.5f * deep);
    }

    std::vector<RiverSoundSpot> Compute(const ValleyData& data) {
        const std::size_t count = ValleyData::GetSampleCount();
        if (data.m_waterLevels.size() != count || data.m_flowX.size() != count || data.m_flowZ.size() != count || data.m_flowDepth.size() != count) {
            return {};
        }
        std::vector<Candidate> candidates;
        for (std::size_t i = 0; i < count; ++i) {
            if (data.m_waterLevels[i] == ValleyData::kNoWater || !(data.m_flowDepth[i] >= kMinWaterDepth)) {
                continue;
            }
            candidates.push_back({ i, ComputeLoudness(std::hypot(data.m_flowX[i], data.m_flowZ[i]), data.m_flowDepth[i]) });
        }
        // やかましい順（同じなら枡の順にして、結果を決まった物にする）
        std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.m_loudness > b.m_loudness; });
        std::vector<RiverSoundSpot> spots;
        for (const Candidate& candidate : candidates) {
            if (static_cast<int>(spots.size()) >= kMaxSpots) {
                break;
            }
            const float x = static_cast<float>(candidate.m_index % ValleyData::kSampleCountX) * ValleyData::kCellSize;
            const float z = static_cast<float>(candidate.m_index / ValleyData::kSampleCountX) * ValleyData::kCellSize;
            const bool isFarEnough = std::all_of(spots.begin(), spots.end(),
                [x, z](const RiverSoundSpot& spot) { return std::hypot(spot.m_x - x, spot.m_z - z) >= kSpotSpacing; });
            if (!isFarEnough) {
                continue;
            }
            spots.push_back({ x, data.m_waterLevels[candidate.m_index], z, kQuietVolume + (1.0f - kQuietVolume) * candidate.m_loudness });
        }
        return spots;
    }

    std::vector<WaterfallSoundSpot> ComputeWaterfalls(const ValleyData& data) {
        const std::size_t count = ValleyData::GetSampleCount();
        if (data.m_waterLevels.size() != count) {
            return {};
        }
        struct Drop final {
            std::size_t m_low = 0; ///< 段差の下の枡
            float m_height = 0.0f;
        };
        std::vector<Drop> drops;
        const auto width = static_cast<std::int64_t>(ValleyData::kSampleCountX);
        const auto height = static_cast<std::int64_t>(ValleyData::kSampleCountZ);
        for (std::int64_t z = 0; z < height; ++z) {
            for (std::int64_t x = 0; x < width; ++x) {
                const auto i = static_cast<std::size_t>(z * width + x);
                const float level = data.m_waterLevels[i];
                if (level == ValleyData::kNoWater) {
                    continue;
                }
                // 4 つの向きの kWaterfallReach 枡までのうち、一番低い水面との差（数枡に分かれて落ちる滝も拾う）
                Drop best{ i, 0.0f };
                for (const auto& [ux, uz] : { std::pair{ 1, 0 }, std::pair{ -1, 0 }, std::pair{ 0, 1 }, std::pair{ 0, -1 } })
                for (std::int64_t reach = 1; reach <= kWaterfallReach; ++reach) {
                    const std::int64_t nx = x + ux * reach;
                    const std::int64_t nz = z + uz * reach;
                    if (nx < 0 || nz < 0 || nx >= width || nz >= height) {
                        continue;
                    }
                    const auto n = static_cast<std::size_t>(nz * width + nx);
                    const float other = data.m_waterLevels[n];
                    if (other != ValleyData::kNoWater && level - other > best.m_height) {
                        best = { n, level - other };
                    }
                }
                if (best.m_height >= kWaterfallMinDrop) {
                    drops.push_back(best);
                }
            }
        }
        std::stable_sort(drops.begin(), drops.end(), [](const Drop& a, const Drop& b) { return a.m_height > b.m_height; });
        std::vector<WaterfallSoundSpot> spots;
        for (const Drop& drop : drops) {
            if (static_cast<int>(spots.size()) >= kMaxWaterfalls) {
                break;
            }
            const float x = static_cast<float>(drop.m_low % ValleyData::kSampleCountX) * ValleyData::kCellSize;
            const float z = static_cast<float>(drop.m_low / ValleyData::kSampleCountX) * ValleyData::kCellSize;
            const bool isFarEnough = std::all_of(spots.begin(), spots.end(),
                [x, z](const WaterfallSoundSpot& spot) { return std::hypot(spot.m_x - x, spot.m_z - z) >= kWaterfallSpacing; });
            if (isFarEnough) {
                spots.push_back({ x, data.m_waterLevels[drop.m_low], z, drop.m_height });
            }
        }
        return spots;
    }
} // namespace RiverSoundSpots
