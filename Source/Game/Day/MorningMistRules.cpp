#include "Game/Day/MorningMist.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "Game/Day/DayCycle.h"

// MorningMist の、場面に触れない決まり（箱の並べ方と、時刻と天気の濃さ）。テストがこのファイルだけを取り込む（朝の川霧の m1・m3）
namespace {
    /// @brief a から b の間で 0 から 1 へなめらかに変わる値。
    [[nodiscard]] float SmoothStep(float a, float b, float value) {
        const float t = std::clamp((value - a) / (b - a), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
} // namespace

std::vector<MistBox> MorningMist::ComputeBoxes(const ValleyData& data) {
    std::vector<MistBox> boxes;
    if (data.m_waterLevels.size() != ValleyData::GetSampleCount()) {
        return boxes;
    }
    const auto step = static_cast<std::uint32_t>(kBoxSpacing / ValleyData::kCellSize);
    for (std::uint32_t z = 0; z < ValleyData::kSampleCountZ; z += step) {
        std::uint32_t minX = ValleyData::kSampleCountX;
        std::uint32_t maxX = 0;
        float levelSum = 0.0f;
        std::uint32_t count = 0;
        for (std::uint32_t x = 0; x < ValleyData::kSampleCountX; ++x) {
            const float level = data.m_waterLevels[static_cast<std::size_t>(z) * ValleyData::kSampleCountX + x];
            if (level == ValleyData::kNoWater) {
                continue;
            }
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            levelSum += level;
            ++count;
        }
        if (count == 0) {
            continue;
        }
        const float level = levelSum / static_cast<float>(count);
        MistBox box;
        box.m_waterLevel = level;
        box.m_width = static_cast<float>(maxX - minX + 1) * ValleyData::kCellSize + 2.0f * kBankMargin;
        box.m_length = kBoxLength;
        box.m_center = Engine::Vector3(0.5f * static_cast<float>(minX + maxX) * ValleyData::kCellSize, level - kBoxSink + 0.5f * kBoxHeight,
            static_cast<float>(z) * ValleyData::kCellSize);
        boxes.push_back(box);
    }
    // 向き: 隣の箱への向き（川に沿う）
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const MistBox& a = boxes[i == 0 ? 0 : i - 1];
        const MistBox& b = boxes[i + 1 < boxes.size() ? i + 1 : i];
        const float dx = b.m_center.x - a.m_center.x;
        const float dz = b.m_center.z - a.m_center.z;
        boxes[i].m_yaw = (std::abs(dx) + std::abs(dz)) > 1e-4f ? std::atan2(dx, dz) : 0.0f;
    }
    return boxes;
}

float MorningMist::ComputeLevel(float hour, const DayWeather& weather) {
    const float h = DayCycle::WrapHour(hour);
    const float endHour = weather.m_kind == WeatherKind::Clear ? kClearEndHour : kCloudyEndHour;
    float level = SmoothStep(kStartHour, kPeakHour, h) * (1.0f - SmoothStep(kFadeStartHour, endHour, h));
    if (weather.m_kind == WeatherKind::Rain && h >= kRainFromHour && h <= kRainToHour) {
        level = std::max(level, kRainLevel);
    }
    return std::clamp(level, 0.0f, 1.0f);
}

