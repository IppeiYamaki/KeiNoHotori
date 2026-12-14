#include "Game/River/ValleyRocks.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <numeric>
#include <string>

#include "Engine/Utility/Json.h"
#include "Engine/Utility/Logger.h"

namespace {
    constexpr float kPi = 3.14159265f;

    /// @brief 決まった乱数（0〜1）。
    [[nodiscard]] float Hash01(std::uint32_t a, std::uint32_t b, std::uint32_t seed) {
        std::uint32_t h = a * 0x8DA6B343u ^ b * 0xD8163841u ^ seed * 0xCB1AB31Fu;
        h ^= h >> 13;
        h *= 0x85EBCA6Bu;
        h ^= h >> 16;
        h *= 0xC2B2AE35u;
        h ^= h >> 16;
        return static_cast<float>(h & 0xFFFFFFu) / 16777215.0f;
    }

    [[nodiscard]] float SmoothStep(float edge0, float edge1, float value) {
        const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    /// @brief 数の欄を読む（無いか数でなければ std::nullopt）。
    [[nodiscard]] std::optional<float> ReadNumber(const Engine::JsonValue& object, std::string_view key) {
        const Engine::JsonValue* const value = object.Find(key);
        if (value == nullptr || !value->IsNumber()) {
            return std::nullopt;
        }
        const auto number = static_cast<float>(value->GetNumber());
        return std::isfinite(number) ? std::optional<float>(number) : std::nullopt;
    }
} // namespace

std::optional<ValleyRocks> ValleyRocks::TryParse(std::string_view text) {
    const std::optional<Engine::JsonValue> root = Engine::TryParseJson(text);
    if (!root.has_value() || !root->IsObject()) {
        return std::nullopt;
    }
    const Engine::JsonValue* const boulders = root->Find("boulders");
    if (boulders == nullptr || !boulders->IsArray()) {
        return std::nullopt;
    }
    ValleyRocks rocks;
    for (std::size_t i = 0; i < boulders->GetSize(); ++i) {
        const Engine::JsonValue& item = *boulders->At(i);
        const std::optional<float> x = ReadNumber(item, "x");
        const std::optional<float> z = ReadNumber(item, "z");
        const std::optional<float> radius = ReadNumber(item, "radius");
        const std::optional<float> top = ReadNumber(item, "top");
        const std::optional<float> angle = ReadNumber(item, "angle");
        const std::optional<float> stretch = ReadNumber(item, "stretch");
        const std::optional<float> base = ReadNumber(item, "base");
        if (!x || !z || !radius || !top || !angle || !stretch || !base || *radius <= 0.0f || *stretch <= 0.0f) {
            return std::nullopt;
        }
        // 試作の座標（z が南）を Engine の座標（z が北）に直す。z を反転するので、回りの向きも反転する
        ValleyBoulder boulder;
        boulder.m_x = *x;
        boulder.m_z = ToEngineValleyZ(*z);
        boulder.m_radius = *radius;
        boulder.m_stretch = *stretch;
        boulder.m_angle = -*angle;
        boulder.m_top = *top;
        boulder.m_base = *base;
        // 赤紫（s2d）: 滝つぼの周りと峡谷の岩のうち、決まった乱数で 3 割
        const bool isNearPlunge = std::hypot(*x - kPlungePrototypeX, *z - kPlungePrototypeZ) <= kReddishPlungeDistance;
        const bool isInGorge = *z >= kGorgeMinPrototypeZ;
        boulder.m_isReddish = (isNearPlunge || isInGorge) && Hash01(static_cast<std::uint32_t>(i), 7u, 11u) < kReddishRatio;
        rocks.m_boulders.push_back(boulder);
    }
    // 川の中の大岩（渓流の書き出しだけにある。形が違えば、読み全体を断る）
    if (const Engine::JsonValue* const channel = root->Find("channelRocks"); channel != nullptr) {
        if (!channel->IsArray()) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < channel->GetSize(); ++i) {
            const Engine::JsonValue& item = *channel->At(i);
            const std::optional<float> x = ReadNumber(item, "x");
            const std::optional<float> z = ReadNumber(item, "z");
            const std::optional<float> radius = ReadNumber(item, "radius");
            const std::optional<float> top = ReadNumber(item, "top");
            const std::optional<float> surface = ReadNumber(item, "surface");
            if (!x || !z || !radius || !top || !surface || *radius <= 0.0f) {
                return std::nullopt;
            }
            rocks.m_channelRocks.push_back({ *x, ToEngineValleyZ(*z), *radius, *top, *surface });
        }
    }
    return rocks;
}

std::optional<ValleyRocks> ValleyRocks::TryLoad(const std::filesystem::path& directory) {
    const std::filesystem::path path = directory / "valley_rocks.json";
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        ENGINE_LOG_ERROR("Cannot open the valley rocks file.");
        return std::nullopt;
    }
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::optional<ValleyRocks> rocks = TryParse(text);
    if (!rocks.has_value()) {
        ENGINE_LOG_ERROR("The valley rocks file is not in the expected form.");
    }
    return rocks;
}

std::vector<ValleyStone> ValleyRocks::ComputeStones(const ValleyData& data, std::uint32_t seed) {
    const std::size_t count = ValleyData::GetSampleCount();
    if (data.m_heights.size() != count || data.m_waterLevels.size() != count || data.m_flowDepth.size() != count || data.m_flowX.size() != count ||
        data.m_flowZ.size() != count) {
        return {};
    }
    const std::vector<float> shore = ComputeValleyShoreDistances(data.m_waterLevels);
    // 候補: 浅い水の点（流れが速く浅いほど重い）と、水際の乾いた点（重さ 0.35）
    struct Candidate final {
        std::size_t m_index = 0;
        float m_weight = 0.0f;
        bool m_isInWater = false;
    };
    std::vector<Candidate> candidates;
    for (std::size_t i = 0; i < count; ++i) {
        const bool hasWater = data.m_waterLevels[i] != ValleyData::kNoWater;
        if (hasWater) {
            const float depth = data.m_flowDepth[i];
            if (!(depth > 0.02f && depth <= kStoneMaxDepth)) {
                continue;
            }
            const float speed = std::hypot(data.m_flowX[i], data.m_flowZ[i]);
            const float weight = 0.25f + 0.75f * SmoothStep(0.3f, 2.0f, speed) * (1.0f - SmoothStep(0.3f, kStoneMaxDepth, depth));
            candidates.push_back({ i, weight, true });
        }
        else if (shore[i] > 0.0f && shore[i] <= kStoneShoreWidth) {
            candidates.push_back({ i, 0.35f, false });
        }
    }
    if (candidates.empty()) {
        return {};
    }
    // 候補を決まった乱数の順に並べ、重さの割合で受けて、間を空けて置く
    std::vector<std::size_t> order(candidates.size());
    std::iota(order.begin(), order.end(), std::size_t{ 0 });
    std::vector<float> keys(candidates.size());
    for (std::size_t k = 0; k < candidates.size(); ++k) {
        keys[k] = Hash01(static_cast<std::uint32_t>(candidates[k].m_index), 1u, seed);
    }
    std::sort(order.begin(), order.end(), [&keys](std::size_t a, std::size_t b) { return keys[a] < keys[b]; });
    std::vector<ValleyStone> stones;
    for (const std::size_t k : order) {
        if (stones.size() >= kTargetStoneCount) {
            break;
        }
        const Candidate& candidate = candidates[k];
        const auto index = static_cast<std::uint32_t>(candidate.m_index);
        if (Hash01(index, 2u, seed) > candidate.m_weight) {
            continue;
        }
        const float x = static_cast<float>(candidate.m_index % ValleyData::kSampleCountX) * ValleyData::kCellSize + (Hash01(index, 3u, seed) - 0.5f) * 0.8f;
        const float z = static_cast<float>(candidate.m_index / ValleyData::kSampleCountX) * ValleyData::kCellSize + (Hash01(index, 4u, seed) - 0.5f) * 0.8f;
        const bool isFarEnough = std::all_of(stones.begin(), stones.end(), [x, z](const ValleyStone& stone) { return std::hypot(stone.m_x - x, stone.m_z - z) >= kStoneSpacing; });
        if (!isFarEnough) {
            continue;
        }
        const float u = Hash01(index, 5u, seed);
        const float size = kStoneMinSize + (kStoneMaxSize - kStoneMinSize) * u * u; // 小さい石を多く
        ValleyStone stone;
        stone.m_x = x;
        stone.m_z = z;
        stone.m_size = size;
        stone.m_y = data.m_heights[candidate.m_index] + size * (0.5f - kStoneSinkRatio);
        stone.m_yaw = Hash01(index, 6u, seed) * 2.0f * kPi;
        stone.m_isInWater = candidate.m_isInWater;
        stones.push_back(stone);
    }
    return stones;
}

std::vector<WalkObstacle> ValleyRocks::ComputeObstacles() const {
    std::vector<WalkObstacle> obstacles;
    obstacles.reserve(m_boulders.size());
    for (const ValleyBoulder& boulder : m_boulders) {
        obstacles.push_back({ boulder.m_x, boulder.m_z, boulder.m_radius * kObstacleRadiusScale });
    }
    return obstacles;
}
