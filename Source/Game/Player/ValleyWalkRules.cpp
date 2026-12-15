#include "Game/Player/ValleyWalkRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <vector>

namespace {
    /// @brief 格子の 1 枡の 4 隅の番号と、枡の中の割合。
    struct CellSample final {
        std::array<std::size_t, 4> m_corners{}; ///< (x, z)、(x+1, z)、(x, z+1)、(x+1, z+1)
        std::array<float, 4> m_weights{};       ///< 同じ順の重み（和は 1）
    };

    [[nodiscard]] CellSample LocateCell(const WalkPosition& position) {
        const float maxX = static_cast<float>(ValleyData::kSampleCountX - 1);
        const float maxZ = static_cast<float>(ValleyData::kSampleCountZ - 1);
        const float x = std::clamp(position.m_x / ValleyData::kCellSize, 0.0f, maxX);
        const float z = std::clamp(position.m_z / ValleyData::kCellSize, 0.0f, maxZ);
        const auto cellX = std::min(static_cast<std::uint32_t>(x), ValleyData::kSampleCountX - 2);
        const auto cellZ = std::min(static_cast<std::uint32_t>(z), ValleyData::kSampleCountZ - 2);
        const float tx = x - static_cast<float>(cellX);
        const float tz = z - static_cast<float>(cellZ);
        const std::size_t base = static_cast<std::size_t>(cellZ) * ValleyData::kSampleCountX + cellX;
        return { { base, base + 1, base + ValleyData::kSampleCountX, base + ValleyData::kSampleCountX + 1 },
            { (1.0f - tx) * (1.0f - tz), tx * (1.0f - tz), (1.0f - tx) * tz, tx * tz } };
    }

    [[nodiscard]] bool IsInsideValley(const WalkPosition& position) {
        const float maxX = static_cast<float>(ValleyData::kSampleCountX - 1) * ValleyData::kCellSize;
        const float maxZ = static_cast<float>(ValleyData::kSampleCountZ - 1) * ValleyData::kCellSize;
        return position.m_x >= 0.0f && position.m_x <= maxX && position.m_z >= 0.0f && position.m_z <= maxZ;
    }

    /// @brief 水平の距離 run で rise 登るときの傾き（度）。
    [[nodiscard]] float SlopeDegrees(float rise, float run) { return std::atan2(rise, run) * 180.0f / std::numbers::pi_v<float>; }

    /// @brief 物の円（体の半径を足す）が、位置 position を止めるか（跳んで上に届いた（乗っている）乗れる物は止めない。J2）。
    /// @note  乗れる物の円は、SampleSupportHeight の足元の円と同じ大きさ。止めない所では、縁でも上に立つ。
    [[nodiscard]] bool IsBlockedBy(const WalkObstacle& obstacle, const WalkPosition& position, float footHeight) {
        if (obstacle.m_isClimbable && footHeight >= obstacle.m_top - ValleyWalkRules::kStepUp) {
            return false;
        }
        return std::hypot(position.m_x - obstacle.m_x, position.m_z - obstacle.m_z) < obstacle.m_radius + ValleyWalkRules::kBodyRadius;
    }
} // namespace

std::vector<std::uint8_t> ValleyWalkRules::ComputeWalkableLayer(const ValleyData& data, const WalkPosition& camp) {
    constexpr auto kCountX = static_cast<std::int32_t>(ValleyData::kSampleCountX);
    constexpr auto kCountZ = static_cast<std::int32_t>(ValleyData::kSampleCountZ);
    const std::size_t count = ValleyData::GetSampleCount();
    if (data.m_heights.size() != count || data.m_waterLevels.size() != count || data.m_walkable.size() != count) {
        return data.m_walkable;
    }
    const auto at = [](std::int32_t x, std::int32_t z) { return static_cast<std::size_t>(z) * ValleyData::kSampleCountX + static_cast<std::size_t>(x); };
    const float maxRise = std::tan(kMaxSlopeDegrees * std::numbers::pi_v<float> / 180.0f);
    // 試作の歩ける範囲からの距離（水際の距離の数え方で、歩ける点を「水」として数える）
    std::vector<float> original(count, ValleyData::kNoWater);
    for (std::size_t i = 0; i < count; ++i) {
        if (data.m_walkable[i] != 0) {
            original[i] = 0.0f;
        }
    }
    const std::vector<float> fromOriginal = ComputeValleyShoreDistances(original);
    // 立てる所（傾きは試作と同じく、前後 1 点の差から）
    std::vector<std::uint8_t> standable(count, 0);
    for (std::int32_t z = 0; z < kCountZ; ++z) {
        for (std::int32_t x = 0; x < kCountX; ++x) {
            const std::size_t i = at(x, z);
            const float edge = static_cast<float>(std::min({ x, z, kCountX - 1 - x, kCountZ - 1 - z })) * ValleyData::kCellSize;
            if (edge < kMinDistanceFromEdge || fromOriginal[i] > kMaxDistanceFromOriginalWalk) {
                continue;
            }
            const std::int32_t xl = std::max(x - 1, 0);
            const std::int32_t xr = std::min(x + 1, kCountX - 1);
            const std::int32_t zu = std::max(z - 1, 0);
            const std::int32_t zd = std::min(z + 1, kCountZ - 1);
            const float dx = (data.m_heights[at(xr, z)] - data.m_heights[at(xl, z)]) / (static_cast<float>(xr - xl) * ValleyData::kCellSize);
            const float dz = (data.m_heights[at(x, zd)] - data.m_heights[at(x, zu)]) / (static_cast<float>(zd - zu) * ValleyData::kCellSize);
            const float depth = data.m_waterLevels[i] == ValleyData::kNoWater ? 0.0f : data.m_waterLevels[i] - data.m_heights[i];
            standable[i] = std::hypot(dx, dz) <= maxRise && depth <= kMaxWadeDepth ? 1 : 0;
        }
    }
    // 拠点から 8 方向にたどる（隣との段差も 45° まで）
    std::vector<std::uint8_t> walkable(count, 0);
    const auto startX = static_cast<std::int32_t>(std::lround(camp.m_x / ValleyData::kCellSize));
    const auto startZ = static_cast<std::int32_t>(std::lround(camp.m_z / ValleyData::kCellSize));
    if (startX < 0 || startZ < 0 || startX >= kCountX || startZ >= kCountZ || standable[at(startX, startZ)] == 0) {
        return data.m_walkable;
    }
    std::vector<std::size_t> stack{ at(startX, startZ) };
    walkable[stack.back()] = 255;
    while (!stack.empty()) {
        const std::size_t i = stack.back();
        stack.pop_back();
        const auto x = static_cast<std::int32_t>(i % ValleyData::kSampleCountX);
        const auto z = static_cast<std::int32_t>(i / ValleyData::kSampleCountX);
        for (std::int32_t oz = -1; oz <= 1; ++oz) {
            for (std::int32_t ox = -1; ox <= 1; ++ox) {
                const std::int32_t nx = x + ox;
                const std::int32_t nz = z + oz;
                if ((ox == 0 && oz == 0) || nx < 0 || nz < 0 || nx >= kCountX || nz >= kCountZ) {
                    continue;
                }
                const std::size_t j = at(nx, nz);
                if (walkable[j] != 0 || standable[j] == 0) {
                    continue;
                }
                const float run = std::hypot(static_cast<float>(ox), static_cast<float>(oz)) * ValleyData::kCellSize;
                if (std::abs(data.m_heights[j] - data.m_heights[i]) > maxRise * run + 0.05f) {
                    continue;
                }
                walkable[j] = 255;
                stack.push_back(j);
            }
        }
    }
    return walkable;
}

float ValleyWalkRules::SampleHeight(const WalkPosition& position) const {
    const CellSample cell = LocateCell(position);
    float height = 0.0f;
    for (std::size_t i = 0; i < cell.m_corners.size(); ++i) {
        height += m_data->m_heights[cell.m_corners[i]] * cell.m_weights[i];
    }
    return height;
}

float ValleyWalkRules::SampleWaterDepth(const WalkPosition& position) const {
    const CellSample cell = LocateCell(position);
    // 水のある隅の水位だけを重みで混ぜる（水の無い隅の印の値を混ぜない）
    float level = 0.0f;
    float weight = 0.0f;
    for (std::size_t i = 0; i < cell.m_corners.size(); ++i) {
        const float cornerLevel = m_data->m_waterLevels[cell.m_corners[i]];
        if (cornerLevel != ValleyData::kNoWater) {
            level += cornerLevel * cell.m_weights[i];
            weight += cell.m_weights[i];
        }
    }
    if (weight <= 0.0f) {
        return 0.0f;
    }
    return std::max(0.0f, level / weight - SampleHeight(position));
}

bool ValleyWalkRules::CanStandAt(const WalkPosition& position, float footHeight) const {
    if (!IsInsideValley(position)) {
        return false;
    }
    const CellSample cell = LocateCell(position);
    float walkable = 0.0f;
    for (std::size_t i = 0; i < cell.m_corners.size(); ++i) {
        walkable += static_cast<float>(m_data->m_walkable[cell.m_corners[i]]) * cell.m_weights[i];
    }
    // 渡る所の飛び石と倒木の橋の上なら、深い水と歩ける範囲の外の上でも立てる（R5）
    if (!IsOnBridge(position, footHeight) && (walkable < 127.5f || SampleWaterDepth(position) > kMaxWadeDepth)) {
        return false;
    }
    return std::none_of(m_obstacles.begin(), m_obstacles.end(), [&position, footHeight](const WalkObstacle& obstacle) { return IsBlockedBy(obstacle, position, footHeight); });
}

float ValleyWalkRules::ComputeObstacleClearance(const WalkPosition& position) const {
    float clearance = std::numeric_limits<float>::max();
    for (const WalkObstacle& obstacle : m_obstacles) {
        clearance = std::min(clearance, std::hypot(position.m_x - obstacle.m_x, position.m_z - obstacle.m_z) - obstacle.m_radius - kBodyRadius);
    }
    return clearance;
}

float ValleyWalkRules::SampleSupportHeight(const WalkPosition& position, float footHeight) const {
    float support = SampleHeight(position);
    for (const WalkObstacle& obstacle : m_obstacles) {
        // 乗れる物の円は、止める円（IsBlockedBy）と同じ「半径 + 体の半径」。縁に立った時も、地形ではなく上に立つ
        if (obstacle.m_isClimbable && obstacle.m_top <= footHeight + kStepUp && obstacle.m_top > support &&
            std::hypot(position.m_x - obstacle.m_x, position.m_z - obstacle.m_z) < obstacle.m_radius + kBodyRadius) {
            support = obstacle.m_top;
        }
    }
    return support;
}

bool ValleyWalkRules::IsOnBridge(const WalkPosition& position, float footHeight) const {
    return std::any_of(m_obstacles.begin(), m_obstacles.end(), [&position, footHeight](const WalkObstacle& obstacle) {
        return obstacle.m_isBridge && footHeight >= obstacle.m_top - kStepUp &&
            std::hypot(position.m_x - obstacle.m_x, position.m_z - obstacle.m_z) < obstacle.m_radius + kBodyRadius;
    });
}

bool ValleyWalkRules::CanMove(const WalkPosition& from, const WalkPosition& to, float footHeight) const {
    if (!CanStandAt(to, footHeight)) {
        return false;
    }
    // 渡る所の上へは、地形（川底）の傾きで止めない。渡る所から降りる時は、行き先の地面が足の高さ + kStepUp より低ければ通す（R5）
    if (IsOnBridge(to, footHeight)) {
        return true;
    }
    if (IsOnBridge(from, footHeight)) {
        return SampleHeight(to) <= footHeight + kStepUp;
    }
    const float run = std::hypot(to.m_x - from.m_x, to.m_z - from.m_z);
    if (run <= 0.0f) {
        return true;
    }
    // 上りも下りも、45° より急なら崖として通さない（w-2）
    return std::abs(SlopeDegrees(SampleHeight(to) - SampleHeight(from), run)) <= kMaxSlopeDegrees;
}

float ValleyWalkRules::ComputeSpeedScale(const WalkPosition& from, const WalkPosition& to, float footHeight) const {
    if (IsOnBridge(from, footHeight)) {
        return 1.0f; // 渡る所の上は、川底の傾きと水で遅くしない（R5）
    }
    const float run = std::hypot(to.m_x - from.m_x, to.m_z - from.m_z);
    float scale = 1.0f;
    if (run > 0.0f) {
        // 30〜45° で遅くする。上りは 0.5 倍まで、下りは 0.7 倍まで（w-3）
        const float degrees = SlopeDegrees(SampleHeight(to) - SampleHeight(from), run);
        const float t = std::clamp((std::abs(degrees) - kSlowSlopeDegrees) / (kMaxSlopeDegrees - kSlowSlopeDegrees), 0.0f, 1.0f);
        scale = 1.0f + ((degrees >= 0.0f ? kSteepSpeedScale : kSteepDownSpeedScale) - 1.0f) * t;
    }
    if (SampleWaterDepth(from) > 0.0f) {
        scale *= kWaterSpeedScale;
    }
    return scale;
}

std::optional<WalkPosition> ValleyWalkRules::SlideAlongObstacles(const WalkPosition& position, float stepX, float stepZ, float footHeight) const {
    constexpr int kMaxPushes = 2;
    constexpr float kMinMove = 1.0e-5f; // これより短ければ、滑れなかったとみなす（m）
    constexpr float kSlideScale = 0.99f; // 縁をかすめる時に、押し出しでわずかに長くなる分を見込んで短くする（1 歩の長さを超えない）
    const WalkPosition full{ position.m_x + stepX, position.m_z + stepZ };
    // この 1 歩で当たりうる物だけを見る
    const float length = std::hypot(stepX, stepZ);
    std::vector<WalkObstacle> nearby;
    bool isFullBlocked = false;
    for (const WalkObstacle& obstacle : m_obstacles) {
        if (std::hypot(position.m_x - obstacle.m_x, position.m_z - obstacle.m_z) < obstacle.m_radius + kBodyRadius + length + kSlideMargin) {
            nearby.push_back(obstacle);
            isFullBlocked = isFullBlocked || IsBlockedBy(obstacle, full, footHeight);
        }
    }
    if (!isFullBlocked || !CanStandAt(position, footHeight)) {
        return std::nullopt; // 止めたのは岸や崖。または、円の中から始まっている（外へ飛び出させない）
    }
    const int count = std::max(1, static_cast<int>(std::ceil(length / kSlideStep)));
    const float partX = stepX * kSlideScale / static_cast<float>(count);
    const float partZ = stepZ * kSlideScale / static_cast<float>(count);
    const float partLength = length / static_cast<float>(count);
    WalkPosition current = position;
    for (int i = 0; i < count; ++i) {
        WalkPosition target{ current.m_x + partX, current.m_z + partZ };
        for (int push = 0; push < kMaxPushes; ++push) {
            // 一番深く入っている円の、縁のすぐ外へ押し出す
            const WalkObstacle* deepest = nullptr;
            float deepestDepth = 0.0f;
            for (const WalkObstacle& obstacle : nearby) {
                if (IsBlockedBy(obstacle, target, footHeight)) {
                    const float depth = obstacle.m_radius + kBodyRadius - std::hypot(target.m_x - obstacle.m_x, target.m_z - obstacle.m_z);
                    if (deepest == nullptr || depth > deepestDepth) {
                        deepest = &obstacle;
                        deepestDepth = depth;
                    }
                }
            }
            if (deepest == nullptr) {
                break;
            }
            const float offsetX = target.m_x - deepest->m_x;
            const float offsetZ = target.m_z - deepest->m_z;
            const float distance = std::hypot(offsetX, offsetZ);
            if (distance <= kMinMove) {
                break; // 円の真ん中では、押し出す向きが決まらない（下の CanMove が止める）
            }
            const float scale = (deepest->m_radius + kBodyRadius + kSlideMargin) / distance;
            target = { deepest->m_x + offsetX * scale, deepest->m_z + offsetZ * scale };
        }
        // 分けた 1 回より長い動きになる押し出しは使わない
        const float moved = std::hypot(target.m_x - current.m_x, target.m_z - current.m_z);
        if (moved > partLength || moved <= kMinMove || !CanMove(current, target, footHeight)) {
            break;
        }
        current = target;
    }
    if (std::hypot(current.m_x - position.m_x, current.m_z - position.m_z) <= kMinMove) {
        return std::nullopt;
    }
    return current;
}

WalkPosition ValleyWalkRules::Step(const WalkPosition& position, float directionX, float directionZ, float deltaTime, float speedScale, float footHeight) const {
    if (!std::isfinite(directionX) || !std::isfinite(directionZ) || !std::isfinite(deltaTime) || deltaTime <= 0.0f || !std::isfinite(speedScale) || speedScale <= 0.0f) {
        return position;
    }
    const float length = std::hypot(directionX, directionZ);
    if (length <= 0.0f) {
        return position;
    }
    const float limit = std::max(length, 1.0f);
    const float distance = kWalkSpeed * speedScale * std::min(deltaTime, kMaxStepSeconds);
    const float dx = directionX / limit * distance;
    const float dz = directionZ / limit * distance;
    const WalkPosition probe{ position.m_x + dx, position.m_z + dz };
    const float scale = ComputeSpeedScale(position, probe, footHeight);
    const float stepX = dx * scale;
    const float stepZ = dz * scale;

    const WalkPosition full{ position.m_x + stepX, position.m_z + stepZ };
    // 行き先には動けるのに途中だけが通れない時（物や深い水を飛び越える時）だけ、kCheckStep ずつに分けて動かす（分けた 1 つずつは下の ResolveStep と同じ決め方）
    if (CanMove(position, full, footHeight) && !CanMoveAlong(position, full, footHeight)) {
        const int count = std::max(1, static_cast<int>(std::ceil(std::hypot(stepX, stepZ) / kCheckStep)));
        WalkPosition current = position;
        for (int i = 0; i < count; ++i) {
            current = ResolveStep(current, stepX / static_cast<float>(count), stepZ / static_cast<float>(count), footHeight);
        }
        return current;
    }
    return ResolveStep(position, stepX, stepZ, footHeight);
}

WalkPosition ValleyWalkRules::ResolveStep(const WalkPosition& position, float stepX, float stepZ, float footHeight) const {
    const WalkPosition full{ position.m_x + stepX, position.m_z + stepZ };
    // どの動きも、途中の点まで kCheckStep ごとに通れる時だけ使う（速い移動や長いコマで、物や深い水を飛び越えない。kCheckStep 以下の動きは前と同じ）
    if (CanMoveAlong(position, full, footHeight)) {
        return full;
    }
    // まっすぐ進めなければ、置いた物の円の縁に沿って滑る（滑る所は、中で kSlideStep ごとに見ている）
    if (const std::optional<WalkPosition> slid = SlideAlongObstacles(position, stepX, stepZ, footHeight); slid.has_value()) {
        return *slid;
    }
    // それもできなければ、x だけ・z だけの動きを大きい方から試す（岸や崖に沿って滑る）
    const WalkPosition alongX{ position.m_x + stepX, position.m_z };
    const WalkPosition alongZ{ position.m_x, position.m_z + stepZ };
    const bool isXFirst = std::abs(stepX) >= std::abs(stepZ);
    const WalkPosition& first = isXFirst ? alongX : alongZ;
    const WalkPosition& second = isXFirst ? alongZ : alongX;
    if (CanMoveAlong(position, first, footHeight)) {
        return first;
    }
    if (CanMoveAlong(position, second, footHeight)) {
        return second;
    }
    return position;
}

bool ValleyWalkRules::CanMoveAlong(const WalkPosition& from, const WalkPosition& to, float footHeight) const {
    const int count = std::max(1, static_cast<int>(std::ceil(std::hypot(to.m_x - from.m_x, to.m_z - from.m_z) / kCheckStep)));
    WalkPosition previous = from;
    for (int i = 1; i <= count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(count);
        const WalkPosition point = i == count ? to : WalkPosition{ from.m_x + (to.m_x - from.m_x) * t, from.m_z + (to.m_z - from.m_z) * t };
        if (!CanMove(previous, point, footHeight)) {
            return false;
        }
        previous = point;
    }
    return true;
}
