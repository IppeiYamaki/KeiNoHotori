#include "Game/River/ValleyForest.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <unordered_map>
#include <utility>

#include "Game/River/ValleyNoise.h"

namespace {
    constexpr float kPi = 3.14159265f;
    constexpr float kDegreesToRadians = kPi / 180.0f;
    constexpr std::int32_t kCountX = static_cast<std::int32_t>(ValleyData::kSampleCountX);
    constexpr std::int32_t kCountZ = static_cast<std::int32_t>(ValleyData::kSampleCountZ);
    /// @brief 床の物を置く、歩ける範囲の外の幅（m。歩ける所から見える斜面の下の方まで）。
    constexpr float kFloorOutsideWidth = 15.0f;
    /// @brief 倒木を置く試しの数の上限と、倒木どうしの真ん中の最小の間（m）。
    constexpr std::uint32_t kLogAttemptCount = 6000;
    constexpr float kLogSpacing = 6.0f; // h2b-3 で倒木を増やしたので 9 から縮めた
    /// @brief 倒木のモデルを地面に埋める深さ（m）。
    constexpr float kLogSinkDepth = 0.06f;
    /// @brief 倒木の当たりの半径の下（m。円の間 1.5 m を歩きの体の半径 0.25 m で抜けないように）。
    constexpr float kLogObstacleMinRadius = 0.55f;

    /// @brief 決まった乱数（0〜1）。
    [[nodiscard]] float Hash01(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t seed) {
        std::uint32_t h = a * 0x8DA6B343u ^ b * 0xD8163841u ^ c * 0x9E3779B9u ^ seed * 0xCB1AB31Fu;
        h ^= h >> 13;
        h *= 0x85EBCA6Bu;
        h ^= h >> 16;
        h *= 0xC2B2AE35u;
        h ^= h >> 16;
        return static_cast<float>(h & 0xFFFFFFu) / 16777215.0f;
    }

    /// @brief 谷の格子を読むための値（点ごとの距離と傾きを先に数えておく）。
    class ValleyGrid final {
    public:
        explicit ValleyGrid(const ValleyData& data) : m_data(data) {
            m_shore = ComputeValleyShoreDistances(data.m_waterLevels);
            // 歩ける範囲の端からの距離（歩ける所の中で数える）と、歩ける所からの距離（外で数える）を、水際の距離の数え方で数える
            std::vector<float> notWalkable(ValleyData::GetSampleCount(), ValleyData::kNoWater);
            std::vector<float> walkable(ValleyData::GetSampleCount(), ValleyData::kNoWater);
            for (std::size_t i = 0; i < notWalkable.size(); ++i) {
                (data.m_walkable[i] != 0 ? walkable : notWalkable)[i] = 0.0f;
            }
            m_walkEdge = ComputeValleyShoreDistances(notWalkable);
            m_fromWalkable = ComputeValleyShoreDistances(walkable);
        }

        /// @brief 一番近い点の番号（範囲の外なら std::nullopt）。
        [[nodiscard]] std::optional<std::size_t> Nearest(float x, float z) const {
            const auto ix = static_cast<std::int32_t>(std::lround(x / ValleyData::kCellSize));
            const auto iz = static_cast<std::int32_t>(std::lround(z / ValleyData::kCellSize));
            if (ix < 0 || iz < 0 || ix >= kCountX || iz >= kCountZ) {
                return std::nullopt;
            }
            return static_cast<std::size_t>(iz) * ValleyData::kSampleCountX + static_cast<std::size_t>(ix);
        }

        /// @brief 地面の高さ（m。双一次で補う。範囲の外は端の値）。
        [[nodiscard]] float Height(float x, float z) const {
            const float fx = std::clamp(x / ValleyData::kCellSize, 0.0f, static_cast<float>(kCountX - 1));
            const float fz = std::clamp(z / ValleyData::kCellSize, 0.0f, static_cast<float>(kCountZ - 1));
            const auto ix = std::min(static_cast<std::int32_t>(fx), kCountX - 2);
            const auto iz = std::min(static_cast<std::int32_t>(fz), kCountZ - 2);
            const float tx = fx - static_cast<float>(ix);
            const float tz = fz - static_cast<float>(iz);
            const auto at = [this](std::int32_t px, std::int32_t pz) { return m_data.m_heights[static_cast<std::size_t>(pz) * ValleyData::kSampleCountX + static_cast<std::size_t>(px)]; };
            const float a = at(ix, iz) + (at(ix + 1, iz) - at(ix, iz)) * tx;
            const float b = at(ix, iz + 1) + (at(ix + 1, iz + 1) - at(ix, iz + 1)) * tx;
            return a + (b - a) * tz;
        }

        /// @brief 置いた物の根元の高さ（m。斜面で浮かないように、周りの低い所に合わせる）。
        [[nodiscard]] float BaseHeight(float x, float z, float reach) const {
            return std::min({ Height(x, z), Height(x + reach, z), Height(x - reach, z), Height(x, z + reach), Height(x, z - reach) });
        }

        /// @brief 傾き（度。置く点と、一番近い格子の点の、急な方）。
        [[nodiscard]] float SlopeDegrees(float x, float z) const {
            return std::max(SlopeAt(x, z), SlopeAt(std::round(x), std::round(z)));
        }

        /// @brief 水の方への水平の単位の向き（水際の距離が減る向き。決まらなければ 0, 0）。
        [[nodiscard]] std::array<float, 2> TowardWater(float x, float z) const {
            const auto distance = [this](float px, float pz) {
                const std::optional<std::size_t> index = Nearest(px, pz);
                return index.has_value() ? m_shore[*index] : 1.0e6f;
            };
            const float gx = distance(x - 1.0f, z) - distance(x + 1.0f, z);
            const float gz = distance(x, z - 1.0f) - distance(x, z + 1.0f);
            const float length = std::hypot(gx, gz);
            if (length < 1.0e-4f) {
                return { 0.0f, 0.0f };
            }
            return { gx / length, gz / length };
        }

        /// @brief 1 点の傾き（度。前後 1 m の差から）。
        [[nodiscard]] float SlopeAt(float x, float z) const {
            const float dx = (Height(x + 1.0f, z) - Height(x - 1.0f, z)) * 0.5f;
            const float dz = (Height(x, z + 1.0f) - Height(x, z - 1.0f)) * 0.5f;
            return std::atan(std::hypot(dx, dz)) / kDegreesToRadians;
        }

        [[nodiscard]] bool HasWater(std::size_t index) const { return m_data.m_waterLevels[index] != ValleyData::kNoWater; }
        [[nodiscard]] bool IsWalkable(std::size_t index) const { return m_data.m_walkable[index] != 0; }
        [[nodiscard]] float Shore(std::size_t index) const { return m_shore[index]; }
        [[nodiscard]] float WalkEdge(std::size_t index) const { return m_walkEdge[index]; }
        [[nodiscard]] float FromWalkable(std::size_t index) const { return m_fromWalkable[index]; }

    private:
        const ValleyData& m_data;
        std::vector<float> m_shore;
        std::vector<float> m_walkEdge;
        std::vector<float> m_fromWalkable;
    };

    /// @brief 岩 1 つ（大岩と川の中の大岩を同じに扱う円）。
    struct RockCircle final {
        float m_x = 0.0f;
        float m_z = 0.0f;
        float m_radius = 0.0f;
        bool m_isWaterside = false; ///< 水際の岩か（苔を置く。h2-7）
    };

    /// @brief 点から一番近い岩の縁までの距離（m。岩の中は負。岩の水際の印も返す）。
    [[nodiscard]] std::pair<float, bool> NearestRockEdge(const std::vector<RockCircle>& rocks, float x, float z) {
        float best = 1.0e6f;
        bool isWaterside = false;
        for (const RockCircle& rock : rocks) {
            const float distance = std::hypot(rock.m_x - x, rock.m_z - z) - rock.m_radius;
            if (distance < best) {
                best = distance;
                isWaterside = rock.m_isWaterside;
            }
        }
        return { best, isWaterside };
    }

    /// @brief 点から線分までの距離（m）。
    [[nodiscard]] float DistanceToLog(const ValleyLog& log, float x, float z) {
        const float dirX = std::sin(log.m_yaw);
        const float dirZ = std::cos(log.m_yaw);
        const float along = std::clamp((x - log.m_x) * dirX + (z - log.m_z) * dirZ, -0.5f * log.m_length, 0.5f * log.m_length);
        return std::hypot(x - (log.m_x + dirX * along), z - (log.m_z + dirZ * along));
    }

    /// @brief 木どうしの間を確かめる格子（8 m の箱。木ごとの半径の和で確かめる）。
    class SpacingGrid final {
    public:
        [[nodiscard]] bool IsFree(float x, float z, float radius) const {
            const std::int32_t cx = Cell(x);
            const std::int32_t cz = Cell(z);
            for (std::int32_t dz = -1; dz <= 1; ++dz) {
                for (std::int32_t dx = -1; dx <= 1; ++dx) {
                    const auto found = m_cells.find(Key(cx + dx, cz + dz));
                    if (found == m_cells.end()) {
                        continue;
                    }
                    for (const auto& point : found->second) {
                        if (std::hypot(point[0] - x, point[1] - z) < radius + point[2]) {
                            return false;
                        }
                    }
                }
            }
            return true;
        }

        void Add(float x, float z, float radius) { m_cells[Key(Cell(x), Cell(z))].push_back({ x, z, radius }); }

    private:
        static constexpr float kCellSize = 8.0f;
        [[nodiscard]] static std::int32_t Cell(float value) { return static_cast<std::int32_t>(std::floor(value / kCellSize)); }
        [[nodiscard]] static std::int64_t Key(std::int32_t x, std::int32_t z) { return (static_cast<std::int64_t>(x) << 32) ^ static_cast<std::uint32_t>(z); }
        std::unordered_map<std::int64_t, std::vector<std::array<float, 3>>> m_cells;
    };

    /// @brief 1 m の枡ごとに、密度の数だけ試しの点を作る（密度が 1 未満なら、その割合で 1 つ）。
    template <typename Density, typename Place>
    void Scatter(std::uint32_t salt, std::uint32_t seed, Density&& density, Place&& place) {
        for (std::int32_t cellZ = 0; cellZ < kCountZ - 1; ++cellZ) {
            for (std::int32_t cellX = 0; cellX < kCountX - 1; ++cellX) {
                const auto ux = static_cast<std::uint32_t>(cellX);
                const auto uz = static_cast<std::uint32_t>(cellZ);
                // 密度は枡の中の決まった点で調べ、その点に置く
                for (std::uint32_t trial = 0; trial < 2; ++trial) {
                    const std::uint32_t key = salt * 4u + trial;
                    const float x = static_cast<float>(cellX) + Hash01(ux, uz, key, seed);
                    const float z = static_cast<float>(cellZ) + Hash01(ux, uz, key + 100u, seed);
                    const float wanted = density(x, z) - static_cast<float>(trial);
                    if (wanted <= 0.0f) {
                        break;
                    }
                    if (Hash01(ux, uz, key + 200u, seed) < wanted) {
                        place(x, z, Hash01(ux, uz, key + 300u, seed), Hash01(ux, uz, key + 400u, seed), Hash01(ux, uz, key + 500u, seed));
                    }
                }
            }
        }
    }
} // namespace

ValleyForest ValleyForest::Compute(const ValleyData& data, const ValleyRocks& rocks, const WalkPosition& camp, const ValleyTrails& trails, std::uint32_t seed) {
    const std::size_t count = ValleyData::GetSampleCount();
    if (data.m_heights.size() != count || data.m_waterLevels.size() != count || data.m_walkable.size() != count) {
        return {};
    }
    const ValleyGrid grid(data);
    ValleyForest forest;
    const auto plants = [&forest](ValleyPlantKind kind) -> std::vector<ValleyPlant>& { return forest.m_plants[static_cast<std::size_t>(kind)]; };

    // 岩の円（大岩は長い向きの半径。水際の岩は、真ん中が水から 6 m の中にある物と、川の中の大岩）
    std::vector<RockCircle> rockCircles;
    for (const ValleyBoulder& boulder : rocks.m_boulders) {
        const std::optional<std::size_t> index = grid.Nearest(boulder.m_x, boulder.m_z);
        const bool isWaterside = index.has_value() && grid.Shore(*index) <= kMossRockShoreWidth + boulder.m_radius;
        rockCircles.push_back({ boulder.m_x, boulder.m_z, boulder.m_radius, isWaterside });
    }
    for (const ValleyChannelRock& rock : rocks.m_channelRocks) {
        rockCircles.push_back({ rock.m_x, rock.m_z, rock.m_radius, true });
    }
    const auto isInCamp = [&camp](float x, float z, float radius) { return std::hypot(x - camp.m_x, z - camp.m_z) < radius; };

    // 倒木（h2-8）: 歩ける、水から離れた、なだらかな所に、両端と真ん中が乗る向きで置く
    for (std::uint32_t attempt = 0; attempt < kLogAttemptCount && forest.m_logs.size() < kLogCount; ++attempt) {
        const float x = Hash01(attempt, 1u, 0u, seed + 7u) * static_cast<float>(kCountX - 1);
        const float z = Hash01(attempt, 2u, 0u, seed + 7u) * static_cast<float>(kCountZ - 1);
        const auto variant = static_cast<std::uint8_t>(std::min(static_cast<std::uint32_t>(Hash01(attempt, 6u, 0u, seed + 7u) * kLogVariantCount), kLogVariantCount - 1u));
        const float scale = kLogMinScale + (kLogMaxScale - kLogMinScale) * Hash01(attempt, 3u, 0u, seed + 7u);
        const float length = kLogModelLengths[variant] * scale;
        const float yaw = Hash01(attempt, 4u, 0u, seed + 7u) * kPi;
        const float dirX = std::sin(yaw);
        const float dirZ = std::cos(yaw);
        bool isOk = !isInCamp(x, z, kCampClearRadius + 0.5f * length + 2.0f);
        for (int step = -2; step <= 2 && isOk; ++step) {
            const float px = x + dirX * length * 0.25f * static_cast<float>(step);
            const float pz = z + dirZ * length * 0.25f * static_cast<float>(step);
            const std::optional<std::size_t> index = grid.Nearest(px, pz);
            isOk = index.has_value() && grid.IsWalkable(*index) && !grid.HasWater(*index) && grid.Shore(*index) >= kLogMinShoreDistance &&
                grid.SlopeDegrees(px, pz) <= kLogMaxSlopeDegrees && NearestRockEdge(rockCircles, px, pz).first > 1.0f && trails.DistanceAt(px, pz) >= kTrailTreeClearance;
        }
        isOk = isOk && std::all_of(forest.m_logs.begin(), forest.m_logs.end(), [x, z](const ValleyLog& other) { return std::hypot(other.m_x - x, other.m_z - z) >= kLogSpacing; });
        if (!isOk) {
            continue;
        }
        ValleyLog log;
        log.m_x = x;
        log.m_z = z;
        log.m_yaw = yaw;
        log.m_length = length;
        log.m_radius = kLogModelRadii[variant] * scale;
        log.m_scale = scale;
        log.m_variant = variant;
        const float startHeight = grid.Height(x - dirX * length * 0.5f, z - dirZ * length * 0.5f);
        const float endHeight = grid.Height(x + dirX * length * 0.5f, z + dirZ * length * 0.5f);
        log.m_pitch = std::atan2(endHeight - startHeight, length);
        log.m_y = std::min(grid.Height(x, z), 0.5f * (startHeight + endHeight)) - kLogSinkDepth;
        forest.m_logs.push_back(log);
    }
    // 渡る所（R5）: 飛び石と倒木の橋を表の線に置く。木・草・岩より先に置き、その上や中に物を置かない
    const auto waterLevel = [&grid, &data](float px, float pz) {
        const std::optional<std::size_t> index = grid.Nearest(px, pz);
        return index.has_value() ? data.m_waterLevels[*index] : ValleyData::kNoWater;
    };
    const auto groundHeight = [&grid](float px, float pz) { return grid.Height(px, pz); };
    for (const RiverCrossing& crossing : RiverCrossings::kTable) {
        if (crossing.m_kind == RiverCrossingKind::kStones) {
            for (const RiverCrossingStone& stone : RiverCrossings::LayoutStones(crossing, groundHeight, waterLevel)) {
                // 頭の高さ（kClimbTopShare の所）を stone.m_top に合わせ、底を足元の一番低い地面より下にする（深すぎれば倍率の上で止め、底は水の中に浮く）
                const float topPerScale = kClimbTopShare * kRockHeightRatio[kCrossingStoneVariant] * kRockRadii[kCrossingStoneVariant][1];
                const float scale = std::clamp((stone.m_top - stone.m_bed + 0.1f) / topPerScale, kCrossingStoneMinScale, kCrossingStoneMaxScale);
                ValleyPlant rock;
                rock.m_x = stone.m_x;
                rock.m_z = stone.m_z;
                rock.m_y = stone.m_top - topPerScale * scale;
                rock.m_yaw = 2.0f * kPi * Hash01(static_cast<std::uint32_t>(forest.m_crossingStones.size()), 1u, 0u, seed + 41u);
                rock.m_scale = scale;
                rock.m_variant = kCrossingStoneVariant;
                plants(ValleyPlantKind::kWetRock).push_back(rock);
                rockCircles.push_back({ stone.m_x, stone.m_z, kRockRadii[kCrossingStoneVariant][0] * scale, false }); // 周りに苔とシダを置かない（川の中なので）
                forest.m_crossingStones.push_back(stone);
            }
            continue;
        }
        // 倒木の橋: 両岸の点を結ぶ線に、岸から kBridgeOverhang ずつ外へ伸ばした長さの、太い 2 つの変種の近い方を置く
        const auto [fromX, fromZ] = RiverCrossings::ToEngine(crossing.m_fromX, crossing.m_fromZ);
        const auto [toX, toZ] = RiverCrossings::ToEngine(crossing.m_toX, crossing.m_toZ);
        const float span = std::hypot(toX - fromX, toZ - fromZ);
        if (span <= 0.0f) {
            continue;
        }
        const float dirX = (toX - fromX) / span;
        const float dirZ = (toZ - fromZ) / span;
        const float length = span + 2.0f * kBridgeOverhang;
        const std::uint8_t variant = std::abs(kLogModelLengths[0] - length) <= std::abs(kLogModelLengths[1] - length) ? 0 : 1;
        ValleyLog log;
        log.m_x = 0.5f * (fromX + toX);
        log.m_z = 0.5f * (fromZ + toZ);
        log.m_yaw = std::atan2(dirX, dirZ);
        log.m_length = length;
        log.m_scale = length / kLogModelLengths[variant];
        log.m_radius = kLogModelRadii[variant] * log.m_scale;
        log.m_variant = variant;
        log.m_isBridge = true;
        // 両端の上が、岸の地面から kBridgeTopAboveBank の高さになるように沈める（端は岸に埋まる）
        const float startHeight = grid.Height(fromX, fromZ);
        const float endHeight = grid.Height(toX, toZ);
        log.m_pitch = std::atan2(endHeight - startHeight, span);
        log.m_y = 0.5f * (startHeight + endHeight) + kBridgeTopAboveBank - kClimbTopShare * 2.0f * log.m_radius;
        forest.m_logs.push_back(log);
    }
    const auto isOnLog = [&forest](float x, float z, float margin) {
        return std::any_of(forest.m_logs.begin(), forest.m_logs.end(), [x, z, margin](const ValleyLog& log) { return DistanceToLog(log, x, z) < log.m_radius + margin; });
    };

    // 広葉樹と杉（h2-1、h2-3、h2-4）
    SpacingGrid spacing;
    const auto treeZone = [&](float x, float z) -> const float* {
        const std::optional<std::size_t> index = grid.Nearest(x, z);
        if (!index.has_value() || grid.HasWater(*index) || grid.Shore(*index) < kTreeMinShoreDistance || isInCamp(x, z, kCampClearRadius) ||
            grid.SlopeDegrees(x, z) > kMaxTreeSlopeDegrees || NearestRockEdge(rockCircles, x, z).first < 0.5f || isOnLog(x, z, 1.0f) ||
            trails.DistanceAt(x, z) < kTrailTreeClearance) {
            return nullptr;
        }
        if (grid.Shore(*index) <= kRiverZoneWidth) {
            return kRiverDensities;
        }
        return grid.IsWalkable(*index) ? kForestDensities : kSlopeDensities;
    };
    const auto placeTree = [&](ValleyPlantKind kind, TreeClass treeClass, float x, float z, float r0, float r1, float r2) {
        std::uint8_t variant = 0;
        if (kind == ValleyPlantKind::kBroadleaf) {
            const std::uint32_t count = GetVariantCount(treeClass);
            variant = static_cast<std::uint8_t>(GetFirstVariant(treeClass) + std::min(static_cast<std::uint32_t>(r2 * static_cast<float>(count)), count - 1u));
        }
        else {
            variant = static_cast<std::uint8_t>(r2 < 0.5f ? 0 : 1);
        }
        const float radius = ComputeSpacingRadius(kind, variant);
        if (!spacing.IsFree(x, z, radius)) {
            return;
        }
        spacing.Add(x, z, radius);
        ValleyPlant plant;
        plant.m_x = x;
        plant.m_z = z;
        plant.m_y = grid.BaseHeight(x, z, 0.6f);
        plant.m_yaw = r0 * 2.0f * kPi;
        plant.m_colorVariation = r2;
        plant.m_variant = variant;
        if (kind == ValleyPlantKind::kBroadleaf) {
            // 大きさの幅（h2b-11）: 巨木はそろえ、大木と中くらいの木は広く、細い木は細いまま
            constexpr float kMinScale[4] = { 0.9f, 0.7f, 0.7f, 0.8f };
            constexpr float kMaxScale[4] = { 1.2f, 1.4f, 1.4f, 1.3f };
            const auto classIndex = static_cast<std::size_t>(treeClass);
            plant.m_scale = kMinScale[classIndex] + (kMaxScale[classIndex] - kMinScale[classIndex]) * r1;
            const std::optional<std::size_t> index = grid.Nearest(x, z);
            if (index.has_value() && grid.Shore(*index) <= kLeanShoreWidth) {
                const std::array<float, 2> toward = grid.TowardWater(x, z);
                if (toward[0] != 0.0f || toward[1] != 0.0f) {
                    plant.m_leanX = toward[0];
                    plant.m_leanZ = toward[1];
                    plant.m_leanAngle = (kLeanMinDegrees + (kLeanMaxDegrees - kLeanMinDegrees) * r1) * kDegreesToRadians;
                }
            }
        }
        else {
            plant.m_scale = 0.85f + 0.3f * r1;
        }
        // 中くらいの木と細い木の 3 割は、幹の下の方から枝を出す変種にする（h2b-12c）
        const float lowBranch = r0 * 7.31f - std::floor(r0 * 7.31f);
        if (kind == ValleyPlantKind::kBroadleaf && (treeClass == TreeClass::kMedium || treeClass == TreeClass::kThin) && lowBranch < kLowBranchRatio) {
            plant.m_variant = treeClass == TreeClass::kMedium ? kLowMediumVariant : kLowThinVariant;
            plants(ValleyPlantKind::kUnderstory).push_back(plant);
            return;
        }
        plants(kind).push_back(plant);
    };
    // 大きい木から先に置き、空いた所へ小さい木を置く（巨木、大木、杉、中くらいの木、細い木の順。h2b-11）
    const auto scatterTrees = [&](std::uint32_t salt, std::size_t densityIndex, ValleyPlantKind kind, TreeClass treeClass) {
        Scatter(salt, seed, [&](float x, float z) { const float* const zone = treeZone(x, z); return zone != nullptr ? zone[densityIndex] : 0.0f; },
            [&](float x, float z, float r0, float r1, float r2) { placeTree(kind, treeClass, x, z, r0, r1, r2); });
    };
    scatterTrees(8u, 0, ValleyPlantKind::kBroadleaf, TreeClass::kGiant);
    scatterTrees(2u, 1, ValleyPlantKind::kBroadleaf, TreeClass::kBig);
    scatterTrees(1u, 4, ValleyPlantKind::kSugi, TreeClass::kBig);
    scatterTrees(7u, 2, ValleyPlantKind::kBroadleaf, TreeClass::kMedium);
    scatterTrees(9u, 3, ValleyPlantKind::kBroadleaf, TreeClass::kThin);
    // 張り根（モデルの見直し 6 回目）: 巨木と大木の根元に、穴が幹に隠れる大きさで置き、地面の傾きに沿わせて少し沈める。急な所と、根が水に届く所には置かない
    for (const ValleyPlant& tree : std::vector<ValleyPlant>(plants(ValleyPlantKind::kBroadleaf))) {
        const TreeClass treeClass = GetTreeClass(tree.m_variant);
        if (treeClass != TreeClass::kGiant && treeClass != TreeClass::kBig) {
            continue;
        }
        // 幹の高さ 0.2 m の半径（形の幹の半径に、根元の張り 1 + 1.2 exp(-3 * 0.2 / 1.6) を掛ける）
        const float trunkRadius = (treeClass == TreeClass::kGiant ? 0.8f : 0.55f) * 1.83f * tree.m_scale;
        const auto cellX = static_cast<std::uint32_t>(tree.m_x * 16.0f);
        const auto cellZ = static_cast<std::uint32_t>(tree.m_z * 16.0f);
        const float r0 = Hash01(cellX, cellZ, 0u, seed + 61u);
        const float r1 = Hash01(cellX, cellZ, 1u, seed + 61u);
        // 大きさの倍率が幅に入る変種の中から選ぶ
        std::uint8_t candidates[kRootVariantCount] = {};
        std::uint32_t candidateCount = 0;
        for (std::uint8_t variant = 0; variant < kRootVariantCount; ++variant) {
            const float scale = kRootHoleToTrunk * trunkRadius / kRootHoleRadii[variant];
            if (scale >= kRootMinScale && scale <= kRootMaxScale) {
                candidates[candidateCount++] = variant;
            }
        }
        if (candidateCount == 0) {
            continue;
        }
        const std::uint8_t variant = candidates[std::min(static_cast<std::uint32_t>(r0 * static_cast<float>(candidateCount)), candidateCount - 1u)];
        const float scale = kRootHoleToTrunk * trunkRadius / kRootHoleRadii[variant];
        const float outer = kRootOuterRadii[variant] * scale;
        const std::optional<std::size_t> index = grid.Nearest(tree.m_x, tree.m_z);
        if (!index.has_value() || grid.Shore(*index) < outer + 0.5f || grid.SlopeDegrees(tree.m_x, tree.m_z) > kRootMaxSlopeDegrees) {
            continue;
        }
        ValleyPlant root;
        root.m_x = tree.m_x;
        root.m_z = tree.m_z;
        root.m_yaw = r1 * 2.0f * kPi;
        root.m_scale = scale;
        root.m_colorVariation = tree.m_colorVariation;
        root.m_variant = variant;
        root.m_y = grid.Height(tree.m_x, tree.m_z) - kRootSink * scale;
        // 根の届く幅での地面の傾きに沿わせる
        const float reach = std::max(0.5f * outer, 0.5f);
        const float gx = (grid.Height(tree.m_x + reach, tree.m_z) - grid.Height(tree.m_x - reach, tree.m_z)) / (2.0f * reach);
        const float gz = (grid.Height(tree.m_x, tree.m_z + reach) - grid.Height(tree.m_x, tree.m_z - reach)) / (2.0f * reach);
        const float slope = std::hypot(gx, gz);
        if (slope > 1.0e-4f) {
            root.m_leanX = -gx / slope;
            root.m_leanZ = -gz / slope;
            root.m_leanAngle = std::atan(slope);
        }
        plants(ValleyPlantKind::kExposedRoot).push_back(root);
    }
    // 中低木（h2b-12a・b）: 歩ける森の床に、目線の前後に葉の茂る 2.5〜4 m の木。木の間を埋めるように置き、獣道から 1.5 m は空ける
    Scatter(16u, seed,
        [&](float x, float z) {
            const float* const zone = treeZone(x, z);
            const std::optional<std::size_t> index = grid.Nearest(x, z);
            if (zone == nullptr || !index.has_value() || !grid.IsWalkable(*index) || trails.DistanceAt(x, z) < kUnderstoryTrailClearance) {
                return 0.0f;
            }
            return zone == kRiverDensities ? kUnderstoryRiverDensity : kUnderstoryForestDensity;
        },
        [&](float x, float z, float r0, float r1, float r2) {
            if (!spacing.IsFree(x, z, kUnderstorySpacingRadius)) {
                return;
            }
            spacing.Add(x, z, kUnderstorySpacingRadius);
            ValleyPlant plant;
            plant.m_x = x;
            plant.m_z = z;
            plant.m_y = grid.BaseHeight(x, z, 0.3f);
            plant.m_yaw = r0 * 2.0f * kPi;
            plant.m_scale = 0.8f + 0.45f * r1;
            plant.m_colorVariation = r2;
            plant.m_variant = static_cast<std::uint8_t>(std::min(static_cast<std::uint32_t>(r2 * kUnderstoryVariantCount), kUnderstoryVariantCount - 1u));
            plants(ValleyPlantKind::kUnderstory).push_back(plant);
        });

    // 床の物（若木・低木・シダ・苔）を置ける所: 歩ける所と、そこから 15 m の外の斜面。水・拠点・急な所・岩と倒木の中は除く
    struct FloorSpot final {
        std::size_t m_index = 0;
        float m_rockEdge = 0.0f;
        bool m_isWatersideRock = false;
    };
    const auto floorSpot = [&](float x, float z) -> std::optional<FloorSpot> {
        const std::optional<std::size_t> index = grid.Nearest(x, z);
        if (!index.has_value() || grid.HasWater(*index) || grid.Shore(*index) < kFloorMinShoreDistance || grid.FromWalkable(*index) > kFloorOutsideWidth ||
            isInCamp(x, z, kCampClearRadius) || grid.SlopeDegrees(x, z) > kMaxFloorSlopeDegrees || isOnLog(x, z, 0.1f) || trails.DistanceAt(x, z) < kTrailFloorClearance) {
            return std::nullopt;
        }
        const auto [rockEdge, isWatersideRock] = NearestRockEdge(rockCircles, x, z);
        if (rockEdge < 0.0f) {
            return std::nullopt;
        }
        return FloorSpot{ *index, rockEdge, isWatersideRock };
    };
    const auto placeFloor = [&](ValleyPlantKind kind, float x, float z, float r0, float r1, float r2, float minScale, float maxScale) {
        ValleyPlant plant;
        plant.m_x = x;
        plant.m_z = z;
        plant.m_y = grid.BaseHeight(x, z, 0.25f);
        plant.m_yaw = r0 * 2.0f * kPi;
        plant.m_scale = minScale + (maxScale - minScale) * r1;
        plant.m_colorVariation = r2;
        plants(kind).push_back(plant);
    };

    const auto pickVariant = [](float r, std::uint8_t count) { return static_cast<std::uint8_t>(std::min(static_cast<std::uint32_t>(r * static_cast<float>(count)), count - 1u)); };
    // 若木（h2-5）: 森の床。変種は広葉樹と同じ 4 つ
    Scatter(3u, seed, [&](float x, float z) { return floorSpot(x, z).has_value() ? kSaplingDensity : 0.0f; },
        [&](float x, float z, float r0, float r1, float r2) {
            placeFloor(ValleyPlantKind::kSapling, x, z, r0, r1, r2, kSaplingMinScale, kSaplingMaxScale);
            plants(ValleyPlantKind::kSapling).back().m_variant = static_cast<std::uint8_t>(GetFirstVariant(TreeClass::kMedium) + (r2 < 0.5f ? 0 : 1)); // 中くらいの木の形を小さくする
        });
    // 針葉樹の幼木（h2b-5、モデルの見直し 6 回目）: 林床の決まった模様の所に群れで置く。変種は高さ 0.2〜1.2 m の 5 種
    Scatter(10u, seed, [&](float x, float z) {
            const std::optional<FloorSpot> spot = floorSpot(x, z);
            return spot.has_value() && ValleyNoise::ValueNoise(x, z, 7.0f, 41u) > 0.62f ? kSeedlingDensity : 0.0f;
        },
        [&](float x, float z, float r0, float r1, float r2) {
            placeFloor(ValleyPlantKind::kSeedling, x, z, r0, r1, r2, kSeedlingMinScale, kSeedlingMaxScale);
            plants(ValleyPlantKind::kSeedling).back().m_variant = pickVariant(r2, kSeedlingVariantCount);
        });
    // 低木（h2-5）: 岸と、森の縁（歩ける範囲の端の近く）
    Scatter(4u, seed, [&](float x, float z) {
            const std::optional<FloorSpot> spot = floorSpot(x, z);
            if (!spot.has_value()) {
                return 0.0f;
            }
            const float shore = grid.Shore(spot->m_index);
            const bool isBank = shore >= kShrubShoreMin && shore <= kShrubShoreMax;
            const bool isEdge = grid.IsWalkable(spot->m_index) && grid.WalkEdge(spot->m_index) <= kShrubEdgeWidth;
            return isBank || isEdge ? kShrubDensity : 0.0f;
        },
        [&](float x, float z, float r0, float r1, float r2) {
            const bool isTall = r0 * 5.17f - std::floor(r0 * 5.17f) < kTallShrubRatio; // 3 割は高さ 2〜3 m の大きい低木（h2b-12d）
            placeFloor(ValleyPlantKind::kShrub, x, z, r0, r1, r2, isTall ? kTallShrubMinScale : 0.8f, isTall ? kTallShrubMaxScale : 1.2f);
            plants(ValleyPlantKind::kShrub).back().m_variant = static_cast<std::uint8_t>(r2 < 0.5f ? 0 : 1);
        });
    // シダ（h2-6）: 川から 10 m の中と岩の周りを濃く、ほかの森の床を薄く。3 つの種類を決まった乱数で選ぶ
    Scatter(5u, seed, [&](float x, float z) {
            const std::optional<FloorSpot> spot = floorSpot(x, z);
            if (!spot.has_value()) {
                return 0.0f;
            }
            if (grid.Shore(spot->m_index) <= kShoreFernShoreWidth) {
                return kShoreFernDensity; // 岸の帯（s4b）
            }
            const bool isNear = grid.Shore(spot->m_index) <= kNearFernShoreWidth || spot->m_rockEdge <= kRockFernWidth;
            return isNear ? kNearFernDensity : kFloorFernDensity;
        },
        [&](float x, float z, float r0, float r1, float r2) {
            const ValleyPlantKind kind = r2 < 0.4f ? ValleyPlantKind::kAutumnFern : r2 < 0.9f ? ValleyPlantKind::kForkedFern : ValleyPlantKind::kRoyalFern; // ゼンマイの株は重いので 1 割（h2b-8）
            placeFloor(kind, x, z, r0, r1, r2, 0.8f, 1.25f); // シダの株のモデルは実寸なので、倍率は 1 の前後
        });
    // 切り株と立ち枯れ（h2b-3）: 森の床（木の間を空けて置く）
    Scatter(11u, seed, [&](float x, float z) { return floorSpot(x, z).has_value() && spacing.IsFree(x, z, 1.0f) ? kStumpDensity : 0.0f; },
        [&](float x, float z, float r0, float r1, float r2) {
            placeFloor(ValleyPlantKind::kStump, x, z, r0, r1, r2, 0.8f, 1.25f); // モデルは実寸
            plants(ValleyPlantKind::kStump).back().m_variant = pickVariant(r2, kStumpVariantCount);
            spacing.Add(x, z, 1.0f);
        });
    Scatter(12u, seed, [&](float x, float z) { return floorSpot(x, z).has_value() && spacing.IsFree(x, z, 1.5f) ? kSnagDensity : 0.0f; },
        [&](float x, float z, float r0, float r1, float r2) {
            placeFloor(ValleyPlantKind::kSnag, x, z, r0, r1, r2, 0.85f, 1.15f);
            plants(ValleyPlantKind::kSnag).back().m_variant = pickVariant(r2, kSnagVariantCount);
            spacing.Add(x, z, 1.5f);
        });
    // 落ちた枝と小枝（h2b-2・h2b-3）
    Scatter(13u, seed, [&](float x, float z) { return floorSpot(x, z).has_value() ? kBranchDensity : 0.0f; },
        [&](float x, float z, float r0, float r1, float r2) {
            placeFloor(ValleyPlantKind::kBranch, x, z, r0, r1, r2, 0.7f, 1.25f);
            plants(ValleyPlantKind::kBranch).back().m_variant = pickVariant(r2, kBranchVariantCount);
        });
    // 林床と斜面の岩（h2b-6）: 歩ける森の床にまばらに、その外の斜面（45° まで）に多めに。傾きに沿わせて、少し埋める
    // （岩どうしの間は岩だけの格子で確かめる。木の間の格子は木の広がりの半径なので、岩には広すぎる）
    SpacingGrid rockSpacing;
    Scatter(15u, seed, [&](float x, float z) {
            const std::optional<std::size_t> index = grid.Nearest(x, z);
            if (!index.has_value() || grid.HasWater(*index) || grid.Shore(*index) < 1.5f || isInCamp(x, z, kCampClearRadius) || grid.FromWalkable(*index) > 25.0f ||
                grid.SlopeDegrees(x, z) > kMaxRockSlopeDegrees || isOnLog(x, z, 0.5f) || trails.DistanceAt(x, z) < kTrailTreeClearance ||
                NearestRockEdge(rockCircles, x, z).first < 0.5f || !rockSpacing.IsFree(x, z, kRockSpacingRadius)) {
                return 0.0f;
            }
            return grid.IsWalkable(*index) ? kFloorRockDensity : kSlopeRockDensity;
        },
        [&](float x, float z, float r0, float r1, float r2) {
            ValleyPlant rock;
            rock.m_x = x;
            rock.m_z = z;
            rock.m_yaw = r0 * 2.0f * kPi;
            rock.m_scale = 0.6f + 1.0f * r1 * r1; // 小さい岩を多く
            rock.m_colorVariation = r2;
            rock.m_variant = pickVariant(r2, kRockVariantCount);
            // 形の底は y = 0 にそろえてあるので、大きさの 1 割ほど埋める
            rock.m_y = grid.BaseHeight(x, z, 0.5f) - 0.1f * kRockRadii[rock.m_variant][1] * rock.m_scale;
            const float gx = (grid.Height(x + 1.0f, z) - grid.Height(x - 1.0f, z)) * 0.5f;
            const float gz = (grid.Height(x, z + 1.0f) - grid.Height(x, z - 1.0f)) * 0.5f;
            const float slope = std::hypot(gx, gz);
            if (slope > 1.0e-4f) {
                // 傾きの半分だけ沿わせる（真に沿わせると斜面から浮く）
                rock.m_leanX = -gx / slope;
                rock.m_leanZ = -gz / slope;
                rock.m_leanAngle = 0.5f * std::atan(slope);
            }
            plants(ValleyPlantKind::kRock).push_back(rock);
            rockSpacing.Add(x, z, kRockSpacingRadius * rock.m_scale);
        });
    // 苔の塊（M1。手の確かめの指摘 5）: 岩の縁・倒木の近く・地面の窪みにだけ置き、根元を埋める。平らな林床の苔は、地形の苔の層だけにする
    // （林床の岩の後に置く。岩の位置を見るため）
    Scatter(6u, seed, [&](float x, float z) {
            const std::optional<FloorSpot> spot = floorSpot(x, z);
            if (!spot.has_value() || grid.SlopeDegrees(x, z) > 30.0f) {
                return 0.0f;
            }
            const bool isNearBoulder = spot->m_rockEdge <= kMossRockEdgeWidth;
            bool isNearRock = false;
            for (const ValleyPlant& rock : plants(ValleyPlantKind::kRock)) {
                if (rock.m_variant < kRockVariantCount) {
                    const float foot = std::max(kRockRadii[rock.m_variant][0], kRockRadii[rock.m_variant][2]) * rock.m_scale;
                    const float edge = std::hypot(rock.m_x - x, rock.m_z - z) - foot;
                    isNearRock = isNearRock || (edge >= 0.0f && edge <= kMossRockEdgeWidth);
                }
            }
            const bool isNearLog = isOnLog(x, z, kMossLogWidth);
            const float around = 0.25f * (grid.Height(x + kMossHollowSpan, z) + grid.Height(x - kMossHollowSpan, z) + grid.Height(x, z + kMossHollowSpan) + grid.Height(x, z - kMossHollowSpan));
            const bool isHollow = around - grid.Height(x, z) > kMossHollowDepth;
            return isNearBoulder || isNearRock || isNearLog || isHollow ? kMossDensity : 0.0f;
        },
        [&](float x, float z, float r0, float r1, float r2) {
            placeFloor(ValleyPlantKind::kMoss, x, z, r0, r1, r2, kMossMinScale, kMossMaxScale);
            ValleyPlant& moss = plants(ValleyPlantKind::kMoss).back();
            moss.m_variant = pickVariant(r2, kMossVariantCount);
            moss.m_y -= kMossSink * moss.m_scale; // 根元を埋めて、地面から生えて見えるように
        });
    // ---- g5: N の岩を、試作の岩と小石の場所と、崖の前に置く ----
    // 赤紫の候補（滝つぼの周りと峡谷。試作の座標の決まりは ValleyRocks と同じ）
    const auto isReddishZone = [](float x, float z) {
        const float prototypeZ = ToEngineValleyZ(z);
        return std::hypot(x - ValleyRocks::kPlungePrototypeX, prototypeZ - ValleyRocks::kPlungePrototypeZ) <= ValleyRocks::kReddishPlungeDistance ||
            prototypeZ >= ValleyRocks::kGorgeMinPrototypeZ;
    };
    // 足跡の半径と高さを包む変種と倍率を選ぶ（変種は、高さ / 足跡の比が近い物。倍率は 1 割大きく包む）
    const auto fitRock = [](float footprint, float height, bool isFlat, std::uint32_t salt, std::uint32_t seedValue) {
        float bestScore = 1.0e9f;
        std::uint8_t bestVariant = 0;
        for (std::uint8_t variant = 0; variant < kRockVariantCount; ++variant) {
            const bool isLedge = kRockHeightRatio[variant] < 1.5f;
            if (isLedge != isFlat) {
                continue;
            }
            const float foot = std::max(kRockRadii[variant][0], kRockRadii[variant][2]);
            const float ratio = kRockHeightRatio[variant] * kRockRadii[variant][1] / foot;
            const float score = std::abs(ratio - height / std::max(footprint, 0.05f)) + 0.15f * Hash01(salt, variant, 9u, seedValue);
            if (score < bestScore) {
                bestScore = score;
                bestVariant = variant;
            }
        }
        const float foot = std::max(kRockRadii[bestVariant][0], kRockRadii[bestVariant][2]);
        const float tall = kRockHeightRatio[bestVariant] * kRockRadii[bestVariant][1];
        const float scale = std::max(footprint * 1.1f / foot, height * 1.1f / tall);
        return std::pair<std::uint8_t, float>{ bestVariant, scale };
    };
    // 森の大岩（g5-1）: 焼いた円錐を包む。高さは試作の根元から頂まで
    for (std::size_t i = 0; i < rocks.m_boulders.size(); ++i) {
        const ValleyBoulder& boulder = rocks.m_boulders[i];
        const auto [variant, scale] = fitRock(boulder.m_radius, boulder.m_top, false, static_cast<std::uint32_t>(i), seed + 21u);
        ValleyPlant rock;
        rock.m_x = boulder.m_x;
        rock.m_z = boulder.m_z;
        rock.m_y = boulder.m_base - 0.15f;
        rock.m_yaw = boulder.m_angle + 0.5f * kPi * Hash01(static_cast<std::uint32_t>(i), 1u, 0u, seed + 21u);
        rock.m_scale = scale;
        rock.m_variant = variant;
        const bool isReddish = boulder.m_isReddish || (isReddishZone(boulder.m_x, boulder.m_z) && Hash01(static_cast<std::uint32_t>(i), 2u, 0u, seed + 21u) < kReddishRatio);
        plants(isReddish ? ValleyPlantKind::kBigRockReddish : ValleyPlantKind::kBigRock).push_back(rock);
    }
    // 川の中の大岩（g5-2）: 焼いた岩を包む。底は周りの川床の低い所、頂は水面 + 試作の高さ
    for (std::size_t i = 0; i < rocks.m_channelRocks.size(); ++i) {
        const ValleyChannelRock& channel = rocks.m_channelRocks[i];
        float bed = grid.Height(channel.m_x, channel.m_z);
        for (int k = 0; k < 8; ++k) {
            const float angle = static_cast<float>(k) * 0.25f * kPi;
            bed = std::min(bed, grid.Height(channel.m_x + std::cos(angle) * channel.m_radius * 1.2f, channel.m_z + std::sin(angle) * channel.m_radius * 1.2f));
        }
        const float height = channel.m_surface + channel.m_top - bed;
        const auto [variant, scale] = fitRock(channel.m_radius, height, false, static_cast<std::uint32_t>(i), seed + 23u);
        ValleyPlant rock;
        rock.m_x = channel.m_x;
        rock.m_z = channel.m_z;
        rock.m_y = bed - 0.1f;
        rock.m_yaw = 2.0f * kPi * Hash01(static_cast<std::uint32_t>(i), 1u, 0u, seed + 23u);
        rock.m_scale = scale;
        rock.m_variant = variant;
        const bool isReddish = isReddishZone(channel.m_x, channel.m_z) && Hash01(static_cast<std::uint32_t>(i), 2u, 0u, seed + 23u) < kReddishRatio;
        plants(isReddish ? ValleyPlantKind::kWetRockReddish : ValleyPlantKind::kWetRock).push_back(rock);
    }
    // 小石（g5-3）: 小さい 2 つの変種を、大きさに合わせて置く。水の中は濡れた岩
    for (std::size_t i = 0; i < rocks.m_stones.size(); ++i) {
        const ValleyStone& stone = rocks.m_stones[i];
        const std::uint8_t variant = Hash01(static_cast<std::uint32_t>(i), 1u, 0u, seed + 25u) < 0.5f ? 0 : 1;
        const float foot = std::max(kRockRadii[variant][0], kRockRadii[variant][2]);
        ValleyPlant rock;
        rock.m_x = stone.m_x;
        rock.m_z = stone.m_z;
        rock.m_y = stone.m_y - 0.5f * stone.m_size;
        rock.m_yaw = stone.m_yaw;
        rock.m_scale = 0.5f * stone.m_size / foot;
        rock.m_variant = variant;
        if (trails.DistanceAt(stone.m_x, stone.m_z) < kTrailFloorClearance) {
            continue;
        }
        plants(stone.m_isInWater ? ValleyPlantKind::kWetRock : ValleyPlantKind::kRock).push_back(rock);
    }
    // 崖の前の岩棚（g5-4）: 45° より急な崖の点のうち、歩ける所が 4 m の中にある所に、等高線に沿って平たい岩棚を置く
    {
        std::vector<std::array<float, 2>> ledges;
        for (std::uint32_t attempt = 0; attempt < 20000 && ledges.size() < kLedgeCount; ++attempt) {
            const float x = 2.0f + Hash01(attempt, 1u, 0u, seed + 27u) * static_cast<float>(kCountX - 5);
            const float z = 2.0f + Hash01(attempt, 2u, 0u, seed + 27u) * static_cast<float>(kCountZ - 5);
            const std::optional<std::size_t> index = grid.Nearest(x, z);
            if (!index.has_value() || grid.IsWalkable(*index) || grid.HasWater(*index) || grid.FromWalkable(*index) > kLedgeMaxWalkDistance ||
                grid.SlopeAt(x, z) < kLedgeCliffDegrees || isInCamp(x, z, kCampClearRadius + 4.0f) || trails.DistanceAt(x, z) < kTrailTreeClearance ||
                grid.Shore(*index) < 2.0f) {
                continue;
            }
            if (!std::all_of(ledges.begin(), ledges.end(), [x, z](const std::array<float, 2>& other) { return std::hypot(other[0] - x, other[1] - z) >= kLedgeSpacing; })) {
                continue;
            }
            ledges.push_back({ x, z });
            const float gx = grid.Height(x + 1.0f, z) - grid.Height(x - 1.0f, z);
            const float gz = grid.Height(x, z + 1.0f) - grid.Height(x, z - 1.0f);
            const float length = std::max(std::hypot(gx, gz), 1.0e-4f);
            // 岩棚の長い向き（モデルの +X）を等高線（傾きに直交）へ。+X は yaw で (cos, −sin) へ回る
            const float contourX = -gz / length;
            const float contourZ = gx / length;
            ValleyPlant rock;
            rock.m_x = x;
            rock.m_z = z;
            rock.m_y = grid.BaseHeight(x, z, 1.5f) - 0.2f;
            rock.m_yaw = std::atan2(-contourZ, contourX);
            rock.m_scale = 1.0f + 1.0f * Hash01(attempt, 3u, 0u, seed + 27u);
            rock.m_variant = Hash01(attempt, 4u, 0u, seed + 27u) < 0.5f ? 4 : 5;
            plants(ValleyPlantKind::kBigRock).push_back(rock);
        }
    }

    // 苔の塊の上か（苔の塊のモデルの半径の目安。① 0.15・② 0.35・③ 0.75・④ 0.3・⑤ 0.75・⑥ 0.6 m。キノコと栗の実が塊に埋もれないように）
    const auto isInMoss = [&](float x, float z) {
        constexpr float kMossRadii[kMossVariantCount] = { 0.15f, 0.35f, 0.75f, 0.3f, 0.75f, 0.6f };
        return std::any_of(plants(ValleyPlantKind::kMoss).begin(), plants(ValleyPlantKind::kMoss).end(), [x, z, &kMossRadii](const ValleyPlant& moss) {
            const float radius = kMossRadii[moss.m_variant] * moss.m_scale;
            return std::abs(moss.m_x - x) < radius && std::abs(moss.m_z - z) < radius && std::hypot(moss.m_x - x, moss.m_z - z) < radius;
        });
    };
    // キノコの群れ（森の彩り）: 林床の苔の塊の間に、3〜7 本の群れで置く。根元は少し埋める
    Scatter(17u, seed, [&](float x, float z) { return floorSpot(x, z).has_value() && grid.SlopeDegrees(x, z) < 30.0f ? kMushroomClusterDensity : 0.0f; },
        [&](float x, float z, float r0, float r1, float r2) {
            const auto cellX = static_cast<std::uint32_t>(x * 16.0f);
            const auto cellZ = static_cast<std::uint32_t>(z * 16.0f);
            const std::uint32_t mushroomCount = kMushroomMinCount + std::min(static_cast<std::uint32_t>(r0 * static_cast<float>(kMushroomMaxCount - kMushroomMinCount + 1)), kMushroomMaxCount - kMushroomMinCount);
            const std::uint8_t variant = pickVariant(r2, kMushroomVariantCount - 1); // 群れの中は同じ種（元の 2 種から。茶のキノコは下の m5 で替える分だけ）
            for (std::uint32_t i = 0; i < mushroomCount; ++i) {
                const float angle = Hash01(cellX, cellZ, i * 4u, seed + 71u) * 2.0f * kPi;
                const float distance = kMushroomClusterRadius * std::sqrt(Hash01(cellX, cellZ, i * 4u + 1u, seed + 71u));
                const float px = x + std::sin(angle) * distance;
                const float pz = z + std::cos(angle) * distance;
                if (!floorSpot(px, pz).has_value() || isInMoss(px, pz)) {
                    continue;
                }
                ValleyPlant mushroom;
                mushroom.m_x = px;
                mushroom.m_z = pz;
                mushroom.m_y = grid.Height(px, pz) - 0.01f;
                mushroom.m_yaw = Hash01(cellX, cellZ, i * 4u + 2u, seed + 71u) * 2.0f * kPi;
                mushroom.m_scale = kMushroomMinScale + (kMushroomMaxScale - kMushroomMinScale) * Hash01(cellX, cellZ, i * 4u + 3u, seed + 71u);
                mushroom.m_colorVariation = r1;
                mushroom.m_variant = variant;
                plants(ValleyPlantKind::kMushroom).push_back(mushroom);
            }
        });
    // 倒木のカワラタケ（森の彩り）: 6 割の倒木の、真ん中の上に 1 つ。向きは倒木の軸にそろえる。渡る所の倒木の橋（川の上。R5）には置かない
    for (std::size_t i = 0; i < forest.m_logs.size(); ++i) {
        const ValleyLog& log = forest.m_logs[i];
        const auto key = static_cast<std::uint32_t>(i);
        if (log.m_isBridge || Hash01(key, 0u, 0u, seed + 73u) >= kBracketLogRatio || isInCamp(log.m_x, log.m_z, kCampClearRadius) || trails.DistanceAt(log.m_x, log.m_z) < kTrailFloorClearance) {
            continue;
        }
        ValleyPlant bracket;
        bracket.m_x = log.m_x;
        bracket.m_z = log.m_z;
        bracket.m_y = log.m_y + kBracketHeightToRadius * log.m_radius;
        bracket.m_yaw = log.m_yaw + (Hash01(key, 1u, 0u, seed + 73u) < 0.5f ? 0.0f : kPi);
        bracket.m_scale = kBracketMinScale + (kBracketMaxScale - kBracketMinScale) * Hash01(key, 2u, 0u, seed + 73u);
        plants(ValleyPlantKind::kBracketFungus).push_back(bracket);
    }
    // 栗の実（森の彩り）: 半分の巨木と大木の根元から 0.8〜3 m に、4〜10 粒を散らす
    for (const ValleyPlant& tree : forest.Get(ValleyPlantKind::kBroadleaf)) {
        const TreeClass treeClass = GetTreeClass(tree.m_variant);
        const auto cellX = static_cast<std::uint32_t>(tree.m_x * 16.0f);
        const auto cellZ = static_cast<std::uint32_t>(tree.m_z * 16.0f);
        if ((treeClass != TreeClass::kGiant && treeClass != TreeClass::kBig) || Hash01(cellX, cellZ, 0u, seed + 79u) >= kNutTreeRatio) {
            continue;
        }
        const std::uint32_t nutCount = kNutMinCount + std::min(static_cast<std::uint32_t>(Hash01(cellX, cellZ, 1u, seed + 79u) * static_cast<float>(kNutMaxCount - kNutMinCount + 1)), kNutMaxCount - kNutMinCount);
        for (std::uint32_t i = 0; i < nutCount; ++i) {
            const float angle = Hash01(cellX, cellZ, 10u + i * 3u, seed + 79u) * 2.0f * kPi;
            const float distance = kNutMinDistance + (kNutMaxDistance - kNutMinDistance) * Hash01(cellX, cellZ, 11u + i * 3u, seed + 79u);
            const float px = tree.m_x + std::sin(angle) * distance;
            const float pz = tree.m_z + std::cos(angle) * distance;
            if (!floorSpot(px, pz).has_value() || isInMoss(px, pz)) {
                continue;
            }
            ValleyPlant nut;
            nut.m_x = px;
            nut.m_z = pz;
            nut.m_y = grid.Height(px, pz) - 0.004f;
            nut.m_yaw = Hash01(cellX, cellZ, 12u + i * 3u, seed + 79u) * 2.0f * kPi;
            nut.m_scale = kNutMinScale + (kNutMaxScale - kNutMinScale) * Hash01(cellX, cellZ, 13u + i * 3u, seed + 79u);
            // 実は横に倒れて転がる
            nut.m_leanX = std::cos(nut.m_yaw);
            nut.m_leanZ = -std::sin(nut.m_yaw);
            nut.m_leanAngle = 1.2f;
            plants(ValleyPlantKind::kNut).push_back(nut);
        }
    }
    // 岩（林床・斜面の岩、大岩、濡れた岩、谷の大岩）の足元の円の中か（落ち葉と水辺の草が岩を貫かないように）
    const auto isOnRock = [&](float px, float pz) {
        if (NearestRockEdge(rockCircles, px, pz).first < kRiparianRockMargin) {
            return true;
        }
        for (const ValleyPlantKind kind : { ValleyPlantKind::kRock, ValleyPlantKind::kBigRock, ValleyPlantKind::kBigRockReddish, ValleyPlantKind::kWetRock, ValleyPlantKind::kWetRockReddish }) {
            for (const ValleyPlant& rock : plants(kind)) {
                if (rock.m_variant >= kRockVariantCount) {
                    continue;
                }
                const float foot = std::max(kRockRadii[rock.m_variant][0], kRockRadii[rock.m_variant][2]) * rock.m_scale;
                if (std::hypot(rock.m_x - px, rock.m_z - pz) < foot + kRiparianRockMargin) {
                    return true;
                }
            }
        }
        return false;
    };
    // 幹（広葉樹と杉）までの水平の距離（m。落ち葉を幹の近くに積もらせる。L2）
    const auto trunkDistance = [&](float px, float pz) {
        float nearest = 1.0e9f;
        for (const ValleyPlantKind kind : { ValleyPlantKind::kBroadleaf, ValleyPlantKind::kSugi }) {
            for (const ValleyPlant& tree : plants(kind)) {
                nearest = std::min(nearest, std::hypot(tree.m_x - px, tree.m_z - pz));
            }
        }
        return nearest;
    };
    // 落ち葉の散らばり（L1・L2）: 1 枚ずつの葉を積んだ網を、幹の近くほど多く、岩を避けて置き、地面に沿わせる（上向きの軸を地面の法線にする）
    Scatter(14u, seed, [&](float x, float z) {
            if (!floorSpot(x, z).has_value() || grid.SlopeDegrees(x, z) >= 25.0f || isOnRock(x, z)) {
                return 0.0f;
            }
            const float distance = trunkDistance(x, z);
            const float t = std::clamp((distance - kLitterNearTrunk) / (kLitterFarTrunk - kLitterNearTrunk), 0.0f, 1.0f);
            const float near = 1.0f - t * t * (3.0f - 2.0f * t);
            return kLitterDensity * (kLitterFarScale + (kLitterNearScale - kLitterFarScale) * near);
        },
        [&](float x, float z, float r0, float r1, float r2) {
            placeFloor(ValleyPlantKind::kLitter, x, z, r0, r1, r2, 0.8f, 1.3f);
            ValleyPlant& litter = plants(ValleyPlantKind::kLitter).back();
            litter.m_variant = pickVariant(r2, kLitterVariantCount);
            litter.m_y = grid.Height(x, z) + 0.01f;
            const float gx = (grid.Height(x + 0.5f, z) - grid.Height(x - 0.5f, z));
            const float gz = (grid.Height(x, z + 0.5f) - grid.Height(x, z - 0.5f));
            const float slope = std::hypot(gx, gz);
            if (slope > 1.0e-4f) {
                litter.m_leanX = -gx / slope;
                litter.m_leanZ = -gz / slope;
                litter.m_leanAngle = std::atan(slope);
            }
        });
    // 第四弾のモデル（plan_wave04_models.md。問 1〜4 は A）
    // m2 低木: 手続きの低木の半分をモデルに替える（低い物は Shrub_01・02、3 割の高い低木は 03・04）。数は増やさない
    {
        std::vector<ValleyPlant>& shrubs = plants(ValleyPlantKind::kShrub);
        std::vector<ValleyPlant> kept;
        for (const ValleyPlant& shrub : shrubs) {
            const auto hx = static_cast<std::uint32_t>(shrub.m_x * 16.0f);
            const auto hz = static_cast<std::uint32_t>(shrub.m_z * 16.0f);
            if (Hash01(hx, hz, 31u, seed + 811u) >= kShrubModelShare) {
                kept.push_back(shrub);
                continue;
            }
            ValleyPlant model = shrub;
            const bool isTall = shrub.m_scale >= kTallShrubMinScale;
            model.m_variant = static_cast<std::uint8_t>((isTall ? 2 : 0) + (Hash01(hx, hz, 32u, seed + 811u) < 0.5f ? 0 : 1));
            model.m_scale = 0.85f + 0.3f * Hash01(hx, hz, 33u, seed + 811u); // モデルは実の大きさ
            plants(ValleyPlantKind::kShrubModel).push_back(model);
        }
        shrubs = std::move(kept);
    }
    // m1 シダ: ゼンマイの 3 割を FernClump_04、ベニシダとコシダの 2 割を FernClump_05 に替える
    for (const ValleyPlantKind kind : { ValleyPlantKind::kRoyalFern, ValleyPlantKind::kAutumnFern, ValleyPlantKind::kForkedFern }) {
        const bool isRoyal = kind == ValleyPlantKind::kRoyalFern;
        std::vector<ValleyPlant>& ferns = plants(kind);
        std::vector<ValleyPlant> kept;
        for (const ValleyPlant& fern : ferns) {
            const auto hx = static_cast<std::uint32_t>(fern.m_x * 16.0f);
            const auto hz = static_cast<std::uint32_t>(fern.m_z * 16.0f);
            if (Hash01(hx, hz, 41u, seed + 823u) >= (isRoyal ? kRoyalFernModelShare : kOtherFernModelShare)) {
                kept.push_back(fern);
                continue;
            }
            ValleyPlant model = fern;
            model.m_variant = isRoyal ? 0 : 1;
            model.m_scale = 0.85f + 0.3f * Hash01(hx, hz, 42u, seed + 823u);
            plants(ValleyPlantKind::kFernModel).push_back(model);
        }
        ferns = std::move(kept);
    }
    // m5 キノコ: 群れ（8 m の升）ごとに、3 割を Mushroom_02 に替える
    for (ValleyPlant& mushroom : plants(ValleyPlantKind::kMushroom)) {
        const auto gx = static_cast<std::uint32_t>(std::floor(mushroom.m_x / 8.0f));
        const auto gz = static_cast<std::uint32_t>(std::floor(mushroom.m_z / 8.0f));
        if (Hash01(gx, gz, 51u, seed + 829u) < kMushroomModelShare) {
            mushroom.m_variant = 2;
        }
    }
    // m3 水辺の草: 水際から 0.3〜2 m の岸に、2〜5 株の群れ。群れの中は同じ種が多い。岩の足元の円の中には置かない（草が岩を貫いて生えないように）
    Scatter(18u, seed, [&](float x, float z) {
            const std::optional<std::size_t> index = grid.Nearest(x, z);
            if (!index.has_value() || grid.HasWater(*index) || isInCamp(x, z, kCampClearRadius)) {
                return 0.0f;
            }
            const float shore = grid.Shore(*index);
            return shore >= kRiparianShoreMin && shore <= kRiparianShoreMax ? kRiparianClusterDensity : 0.0f;
        },
        [&](float x, float z, float r0, float r1, float r2) {
            const auto cx = static_cast<std::uint32_t>(x * 16.0f);
            const auto cz = static_cast<std::uint32_t>(z * 16.0f);
            const std::uint8_t mainVariant = pickVariant(r2, kRiparianVariantCount);
            const auto clusterSize = 2u + static_cast<std::uint32_t>(r1 * 3.999f);
            for (std::uint32_t i = 0; i < clusterSize; ++i) {
                const float angle = Hash01(cx, cz, 60u + i, seed + 839u) * 2.0f * kPi;
                const float distance = kRiparianClusterRadius * std::sqrt(Hash01(cx, cz, 70u + i, seed + 839u));
                const float px = x + std::sin(angle) * distance;
                const float pz = z + std::cos(angle) * distance;
                const std::optional<std::size_t> index = grid.Nearest(px, pz);
                if (!index.has_value() || grid.HasWater(*index) || grid.Shore(*index) > kRiparianShoreMax + 0.5f || isOnRock(px, pz)) {
                    continue;
                }
                ValleyPlant plant;
                plant.m_x = px;
                plant.m_z = pz;
                plant.m_y = grid.Height(px, pz) - 0.02f;
                plant.m_yaw = Hash01(cx, cz, 80u + i, seed + 839u) * 2.0f * kPi + r0;
                plant.m_scale = 0.8f + 0.5f * Hash01(cx, cz, 90u + i, seed + 839u);
                plant.m_colorVariation = r2;
                plant.m_variant = Hash01(cx, cz, 100u + i, seed + 839u) < 0.75f ? mainVariant : pickVariant(Hash01(cx, cz, 110u + i, seed + 839u), kRiparianVariantCount);
                plants(ValleyPlantKind::kRiparian).push_back(plant);
            }
        });
    // m4 幹のつると垂れる苔: 大木と巨木の広葉樹の 15% につる（幹の北側の根元から）、別の 10% に垂れる苔（幹の 2〜4 m）
    for (const ValleyPlant& tree : plants(ValleyPlantKind::kBroadleaf)) {
        const TreeClass treeClass = GetTreeClass(tree.m_variant);
        if (treeClass != TreeClass::kGiant && treeClass != TreeClass::kBig) {
            continue;
        }
        const auto hx = static_cast<std::uint32_t>(tree.m_x * 8.0f);
        const auto hz = static_cast<std::uint32_t>(tree.m_z * 8.0f);
        const float r = Hash01(hx, hz, 121u, seed + 853u);
        const float radius = ComputeTrunkRadius(ValleyPlantKind::kBroadleaf, tree.m_variant, tree.m_scale);
        if (r < kTrunkClimberShare) {
            // つるのモデルは、直径 0.6 m の幹の根元の真ん中が原点で、+Z（北）の側に付く。幹の太さに合わせて大きくし、向きを少しずらす
            ValleyPlant vine;
            vine.m_x = tree.m_x;
            vine.m_z = tree.m_z;
            vine.m_y = tree.m_y - 0.05f;
            vine.m_yaw = (Hash01(hx, hz, 122u, seed + 853u) - 0.5f) * 0.8f;
            vine.m_scale = std::max(radius / kClimberModelTrunkRadius, 1.0f);
            plants(ValleyPlantKind::kTrunkClimber).push_back(vine);
        }
        else if (r < kTrunkClimberShare + kHangingMossShare) {
            // 垂れる苔のモデルは、枝の付け根が原点で、下へ 0.84 m 垂れる。幹の表から少し離し、2〜4 m の高さに 1〜2 房
            const std::uint32_t tufts = Hash01(hx, hz, 123u, seed + 853u) < 0.5f ? 2u : 1u;
            for (std::uint32_t i = 0; i < tufts; ++i) {
                const float angle = Hash01(hx, hz, 124u + i, seed + 853u) * 2.0f * kPi;
                ValleyPlant moss;
                moss.m_x = tree.m_x + std::sin(angle) * (radius + 0.12f);
                moss.m_z = tree.m_z + std::cos(angle) * (radius + 0.12f);
                moss.m_y = tree.m_y + 2.0f + 2.0f * Hash01(hx, hz, 126u + i, seed + 853u);
                moss.m_yaw = angle;
                moss.m_scale = 0.9f + 0.5f * Hash01(hx, hz, 128u + i, seed + 853u);
                plants(ValleyPlantKind::kHangingMoss).push_back(moss);
            }
        }
    }
    return forest;
}

float ValleyForest::ComputeTrunkRadius(ValleyPlantKind kind, std::uint8_t variant, float scale) {
    // 目線の高さの葉の木（h2b-12e）: 中低木は 0.3 m、低い枝の木は中くらいの木と細い木と同じ
    if (kind == ValleyPlantKind::kUnderstory) {
        const float base = variant == kLowMediumVariant ? 0.4f : variant == kLowThinVariant ? 0.25f : 0.3f;
        return std::clamp(base * (variant < kUnderstoryVariantCount ? 1.0f : scale), kTrunkMinRadius, kTrunkMaxRadius);
    }
    // 形の幹の半径（根元の張りを少し見込む）
    constexpr float kBase[4] = { 1.0f, 0.7f, 0.4f, 0.25f }; // 巨木・大木・中くらいの木・細い木
    const float base = kind == ValleyPlantKind::kSugi ? 0.6f : kBase[static_cast<std::size_t>(GetTreeClass(variant))];
    return std::clamp(base * scale, kTrunkMinRadius, kTrunkMaxRadius);
}

std::uint8_t ValleyForest::ComputeAutumnTint(const ValleyPlant& plant) {
    const float r = Hash01(static_cast<std::uint32_t>(plant.m_x * 8.0f), static_cast<std::uint32_t>(plant.m_z * 8.0f), 7u, 0xA17u);
    if (r < kAutumnYellowFrom) {
        return 0;
    }
    return r < kAutumnOrangeFrom ? 1 : r < kAutumnRedFrom ? 2 : 3;
}

float ValleyForest::ComputeSpacingRadius(ValleyPlantKind kind, std::uint8_t variant) {
    constexpr float kRadius[4] = { kGiantSpacingRadius, kBigSpacingRadius, kMediumSpacingRadius, kThinSpacingRadius };
    return kind == ValleyPlantKind::kSugi ? kSugiSpacingRadius : kRadius[static_cast<std::size_t>(GetTreeClass(variant))];
}

std::vector<WalkObstacle> ValleyForest::ComputeObstacles(const ValleyData& data) const {
    std::vector<WalkObstacle> obstacles;
    if (data.m_walkable.size() != ValleyData::GetSampleCount()) {
        return obstacles;
    }
    const auto isWalkable = [&data](float x, float z) {
        const auto ix = static_cast<std::int32_t>(std::lround(x));
        const auto iz = static_cast<std::int32_t>(std::lround(z));
        return ix >= 0 && iz >= 0 && ix < kCountX && iz < kCountZ && data.m_walkable[static_cast<std::size_t>(iz) * ValleyData::kSampleCountX + static_cast<std::size_t>(ix)] != 0;
    };
    // 切り株と立ち枯れ（歩ける所だけ。h2b-3）
    for (const ValleyPlantKind kind : { ValleyPlantKind::kStump, ValleyPlantKind::kSnag }) {
        for (const ValleyPlant& plant : Get(kind)) {
            if (isWalkable(plant.m_x, plant.m_z)) {
                obstacles.push_back({ plant.m_x, plant.m_z, std::clamp(0.4f * plant.m_scale, kTrunkMinRadius, kTrunkMaxRadius) });
            }
        }
    }
    // 林床の岩・岩棚・水の中の岩（歩ける所の、0.4 m より大きい物だけ。h2b-6・g5-7。森の大岩の当たりは ValleyRocks が付ける）
    std::vector<ValleyPlant> walkRocks = Get(ValleyPlantKind::kRock);
    for (const ValleyPlant& rock : Get(ValleyPlantKind::kBigRock)) {
        if (kRockHeightRatio[rock.m_variant] < 1.5f) {
            walkRocks.push_back(rock); // 岩棚だけ（森の大岩は除く）
        }
    }
    walkRocks.insert(walkRocks.end(), Get(ValleyPlantKind::kWetRock).begin(), Get(ValleyPlantKind::kWetRock).end());
    walkRocks.insert(walkRocks.end(), Get(ValleyPlantKind::kWetRockReddish).begin(), Get(ValleyPlantKind::kWetRockReddish).end());
    for (const ValleyPlant& rock : walkRocks) {
        const float radius = 0.8f * std::max(kRockRadii[rock.m_variant][0], kRockRadii[rock.m_variant][2]) * rock.m_scale;
        if (radius >= 0.4f && isWalkable(rock.m_x, rock.m_z)) {
            // 上に乗れる（形の高さの kClimbTopShare。岩の上は丸いので、てっぺんより少し低くする。J1）
            const float top = rock.m_y + kClimbTopShare * kRockHeightRatio[rock.m_variant] * kRockRadii[rock.m_variant][1] * rock.m_scale;
            obstacles.push_back({ rock.m_x, rock.m_z, std::min(radius, 2.0f), true, top });
        }
    }
    // 歩ける所の近くの幹（歩ける範囲の端から 1 m の外の木は、歩いて触れないので数えない）
    for (const ValleyPlantKind kind : { ValleyPlantKind::kBroadleaf, ValleyPlantKind::kSugi, ValleyPlantKind::kUnderstory }) {
        for (const ValleyPlant& plant : Get(kind)) {
            const float reach = 1.0f;
            if (isWalkable(plant.m_x, plant.m_z) || isWalkable(plant.m_x + reach, plant.m_z) || isWalkable(plant.m_x - reach, plant.m_z) ||
                isWalkable(plant.m_x, plant.m_z + reach) || isWalkable(plant.m_x, plant.m_z - reach)) {
                obstacles.push_back({ plant.m_x, plant.m_z, ComputeTrunkRadius(kind, plant.m_variant, plant.m_scale) });
            }
        }
    }
    // 倒木は 1.5 m おきの円
    for (const ValleyLog& log : m_logs) {
        const float dirX = std::sin(log.m_yaw);
        const float dirZ = std::cos(log.m_yaw);
        const auto stepCount = static_cast<std::int32_t>(std::floor(log.m_length / kLogObstacleStep));
        const float radius = std::max(log.m_radius + 0.1f, kLogObstacleMinRadius);
        // 上に乗れる（軸の上の高さ。軸の上り下りに沿う。J1）
        const auto logTop = [&log](float along) { return log.m_y + kClimbTopShare * 2.0f * log.m_radius + along * std::sin(log.m_pitch); };
        for (std::int32_t step = 0; step <= stepCount; ++step) {
            const float along = -0.5f * log.m_length + std::min(static_cast<float>(step) * kLogObstacleStep, log.m_length);
            obstacles.push_back({ log.m_x + dirX * along, log.m_z + dirZ * along, radius, true, logTop(along), log.m_isBridge });
        }
        // 端が 1.5 m の倍数でなければ、端にも 1 つ
        if (static_cast<float>(stepCount) * kLogObstacleStep < log.m_length - 0.01f) {
            obstacles.push_back({ log.m_x + dirX * 0.5f * log.m_length, log.m_z + dirZ * 0.5f * log.m_length, radius, true, logTop(0.5f * log.m_length), log.m_isBridge });
        }
    }
    // 渡る所の飛び石（R5。歩ける範囲の外の深い水の上にもあるので、歩ける所かを見ない）
    for (const RiverCrossingStone& stone : m_crossingStones) {
        obstacles.push_back({ stone.m_x, stone.m_z, stone.m_radius, true, stone.m_top, true });
    }
    return obstacles;
}
