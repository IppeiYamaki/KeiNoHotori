#include "Game/River/RiverWaterfalls.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace {
    struct LipCell final {
        std::int64_t m_x = 0;
        std::int64_t m_z = 0;
        float m_level = 0.0f;
        float m_poolHeight = 0.0f;
    };
} // namespace

namespace RiverWaterfalls {
    std::vector<WaterfallLip> ComputeLips(const ValleyData& data) {
        std::vector<WaterfallLip> lips;
        if (data.m_waterLevels.size() != ValleyData::GetSampleCount()) {
            return lips;
        }
        const auto width = static_cast<std::int64_t>(ValleyData::kSampleCountX);
        const auto height = static_cast<std::int64_t>(ValleyData::kSampleCountZ);
        const auto levelAt = [&data, width, height](std::int64_t x, std::int64_t z) {
            if (x < 0 || z < 0 || x >= width || z >= height) {
                return ValleyData::kNoWater;
            }
            return data.m_waterLevels[static_cast<std::size_t>(z * width + x)];
        };
        constexpr std::array<std::array<std::int64_t, 2>, 4> kDirections{ { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } } };
        for (const auto& [dx, dz] : kDirections) {
            // 落ちる向きごとに、落ち口の枡を集める
            std::vector<LipCell> cells;
            for (std::int64_t z = 0; z < height; ++z) {
                for (std::int64_t x = 0; x < width; ++x) {
                    const float level = levelAt(x, z);
                    const float next = levelAt(x + dx, z + dz);
                    const float behind = levelAt(x - dx, z - dz);
                    if (level == ValleyData::kNoWater || next == ValleyData::kNoWater || behind == ValleyData::kNoWater) {
                        continue;
                    }
                    // すぐ隣から下がり始め、上（落ちる向きの逆）は平ら
                    if (level - next < kFlatTolerance || std::abs(level - behind) > kFlatTolerance) {
                        continue;
                    }
                    // 落ちる先の kReach 枡までで一番低い水面が、kMinDrop 以上下
                    float lowest = level;
                    for (int reach = 1; reach <= kReach; ++reach) {
                        const float other = levelAt(x + dx * reach, z + dz * reach);
                        if (other != ValleyData::kNoWater) {
                            lowest = std::min(lowest, other);
                        }
                    }
                    if (level - lowest < kMinDrop) {
                        continue;
                    }
                    // 滝つぼの水面: 落ちる向きへ、隣どうしの差が kPoolTolerance より小さくなる所まで進む
                    float pool = next;
                    for (std::int64_t step = 1; step < 32; ++step) {
                        const float a = levelAt(x + dx * step, z + dz * step);
                        const float b = levelAt(x + dx * (step + 1), z + dz * (step + 1));
                        if (a == ValleyData::kNoWater || b == ValleyData::kNoWater) {
                            pool = a == ValleyData::kNoWater ? pool : a;
                            break;
                        }
                        if (std::abs(a - b) < kPoolTolerance) {
                            pool = b;
                            break;
                        }
                        pool = b;
                    }
                    if (level - pool < kMinDrop) {
                        continue;
                    }
                    cells.push_back({ x, z, level, pool });
                }
            }
            // 落ちる向きに直角に並び、高さのそろう枡を 1 本の線にまとめる
            const std::int64_t ax = dz != 0 ? 1 : 0; // 線の向き（枡）
            const std::int64_t az = dx != 0 ? 1 : 0;
            std::vector<bool> used(cells.size(), false);
            for (std::size_t i = 0; i < cells.size(); ++i) {
                if (used[i]) {
                    continue;
                }
                used[i] = true;
                std::int64_t lo = 0;
                std::int64_t hi = 0;
                float pool = cells[i].m_poolHeight;
                const auto findAt = [&](std::int64_t offset) -> std::size_t {
                    for (std::size_t j = 0; j < cells.size(); ++j) {
                        if (!used[j] && cells[j].m_x == cells[i].m_x + ax * offset && cells[j].m_z == cells[i].m_z + az * offset &&
                            std::abs(cells[j].m_level - cells[i].m_level) <= kFlatTolerance) {
                            return j;
                        }
                    }
                    return cells.size();
                };
                for (std::size_t j = findAt(hi + 1); j < cells.size(); j = findAt(hi + 1)) {
                    used[j] = true;
                    ++hi;
                    pool = std::max(pool, cells[j].m_poolHeight); // 端の枡は滝の面の途中の低い水位を拾うことがあるので、線の中の一番高い値
                }
                for (std::size_t j = findAt(lo - 1); j < cells.size(); j = findAt(lo - 1)) {
                    used[j] = true;
                    --lo;
                    pool = std::max(pool, cells[j].m_poolHeight); // 端の枡は滝の面の途中の低い水位を拾うことがあるので、線の中の一番高い値
                }
                const float cell = ValleyData::kCellSize;
                const float edgeX = (static_cast<float>(cells[i].m_x) + 0.5f * static_cast<float>(dx)) * cell;
                const float edgeZ = (static_cast<float>(cells[i].m_z) + 0.5f * static_cast<float>(dz)) * cell;
                const float level = cells[i].m_level;
                WaterfallLip lip;
                lip.m_start = Engine::Vector3(edgeX + (static_cast<float>(lo) - 0.5f) * static_cast<float>(ax) * cell, level,
                    edgeZ + (static_cast<float>(lo) - 0.5f) * static_cast<float>(az) * cell);
                lip.m_end = Engine::Vector3(edgeX + (static_cast<float>(hi) + 0.5f) * static_cast<float>(ax) * cell, level,
                    edgeZ + (static_cast<float>(hi) + 0.5f) * static_cast<float>(az) * cell);
                lip.m_direction = Engine::Vector3(static_cast<float>(dx), 0.0f, static_cast<float>(dz));
                lip.m_poolHeight = pool;
                lip.m_drop = level - pool;
                lips.push_back(lip);
            }
        }
        std::stable_sort(lips.begin(), lips.end(), [](const WaterfallLip& a, const WaterfallLip& b) { return a.m_drop > b.m_drop; });
        return lips;
    }

    float ComputeAmount(float drop) {
        const float t = std::clamp((drop - kMinDrop) / (kFullAmountDrop - kMinDrop), 0.0f, 1.0f);
        return kMinAmount + (1.0f - kMinAmount) * t;
    }

    float ComputeStreakScale(float drop) {
        if (!std::isfinite(drop)) {
            return 1.0f;
        }
        return std::clamp(kStreakBase + drop * kStreakPerMeter, kStreakMin, 1.0f);
    }

    float ComputeColorScale(float drop) {
        if (!std::isfinite(drop)) {
            return 1.0f;
        }
        return std::clamp(kColorBase + drop * kColorPerMeter, kColorMin, 1.0f);
    }
} // namespace RiverWaterfalls
