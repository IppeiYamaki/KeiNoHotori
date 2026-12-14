#include "Game/Day/Weather.h"

#include <algorithm>

namespace {
    /// @brief 日の番号と塩から、0〜1 の決まりの乱数。
    [[nodiscard]] float HashUnit(std::uint32_t day, std::uint32_t salt) {
        std::uint32_t h = day * 2654435761u + salt * 0x85EBCA6Bu + 0x27D4EB2Fu;
        h ^= h >> 16;
        h *= 0x7FEB352Du;
        h ^= h >> 15;
        h *= 0x846CA68Bu;
        h ^= h >> 16;
        return static_cast<float>(h & 0xFFFFu) / 65535.0f;
    }

    [[nodiscard]] float Saturate(float value) { return std::clamp(value, 0.0f, 1.0f); }
} // namespace

DayWeather Weather::MakeDay(std::uint32_t day, WeatherKind kind) {
    DayWeather weather;
    weather.m_kind = kind;
    const float cloudRandom = HashUnit(day, 2);
    switch (kind) {
    case WeatherKind::Clear:
        weather.m_baseCloud = 0.15f + 0.30f * cloudRandom;
        break;
    case WeatherKind::Cloudy:
        weather.m_baseCloud = 0.72f + 0.16f * cloudRandom;
        break;
    case WeatherKind::Rain:
    case WeatherKind::Count:
        weather.m_kind = WeatherKind::Rain;
        weather.m_baseCloud = 0.62f + 0.12f * cloudRandom;
        weather.m_rainStartHour = kRainStartMin + (kRainStartMax - kRainStartMin) * HashUnit(day, 3);
        weather.m_rainEndHour = weather.m_rainStartHour + kRainLengthMin + (kRainLengthMax - kRainLengthMin) * HashUnit(day, 4);
        break;
    }
    return weather;
}

DayWeather Weather::ComputeDay(std::uint32_t day) {
    if (day == kAlwaysClearDay) {
        return MakeDay(day, WeatherKind::Clear);
    }
    const float random = HashUnit(day, 1);
    const WeatherKind kind = random < kClearChance ? WeatherKind::Clear : random < kClearChance + kCloudyChance ? WeatherKind::Cloudy : WeatherKind::Rain;
    return MakeDay(day, kind);
}

float Weather::ComputeRainIntensity(const DayWeather& weather, float hour) {
    if (weather.m_kind != WeatherKind::Rain) {
        return 0.0f;
    }
    // 降り始めから上がり、降り終わりの前から下がる（日はまたがない）
    const float rise = Saturate((hour - weather.m_rainStartHour) / kRainFadeHours);
    const float fall = Saturate((weather.m_rainEndHour - hour) / kRainFadeHours);
    return kLightRainIntensity * std::min(rise, fall);
}

float Weather::ComputeCloudCoverage(const DayWeather& weather, float hour) {
    if (weather.m_kind != WeatherKind::Rain) {
        return weather.m_baseCloud;
    }
    // 雨の前後 1 時間で、雨の雲へ寄せる
    const float rise = Saturate((hour - (weather.m_rainStartHour - 1.0f)) / 1.0f);
    const float fall = Saturate(((weather.m_rainEndHour + 1.0f) - hour) / 1.0f);
    const float t = std::min(rise, fall);
    return weather.m_baseCloud + (kRainCloud - weather.m_baseCloud) * t;
}

float Weather::ComputeOvercast(float cloudCoverage) { return Saturate((cloudCoverage - 0.5f) / 0.42f); }

float Weather::ComputeBiteIntervalScale(const DayWeather& weather, float hour) {
    switch (ClassifyNow(weather, hour)) {
    case 1:
        return kCloudyBiteScale;
    case 2:
        return kRainBiteScale;
    default:
        return 1.0f;
    }
}

std::uint8_t Weather::ClassifyNow(const DayWeather& weather, float hour) {
    switch (weather.m_kind) {
    case WeatherKind::Cloudy:
        return 1;
    case WeatherKind::Rain:
        return ComputeRainIntensity(weather, hour) > 0.05f ? 2 : 1;
    default:
        return 0;
    }
}
