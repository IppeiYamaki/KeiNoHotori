#include "Game/Day/DayCycle.h"

#include <algorithm>
#include <cmath>

namespace {
    constexpr float kPi = 3.14159265358979f;
    constexpr float kDegreesToRadians = kPi / 180.0f;
    /// @brief 昼の光の色（わずかに暖かい白）と、朝夕の色（橙）と、月の光の色（青白い）。
    const Engine::Vector3 kDayColor(1.0f, 0.96f, 0.90f);
    const Engine::Vector3 kDuskColor(1.0f, 0.62f, 0.36f);
    const Engine::Vector3 kMoonColor(0.62f, 0.72f, 1.0f);
    /// @brief 昼の光の強さ（今の Game01 の値）と、月の光の強さ（0.06 から下げた。計画 plan_settings_look.md の S3）。
    constexpr float kDayIntensity = 0.85f;
    constexpr float kMoonIntensity = 0.04f;

    [[nodiscard]] float Saturate(float value) { return std::clamp(value, 0.0f, 1.0f); }

    /// @brief 高さと方位（度）の向き（空の方を向く単位の向き）。
    [[nodiscard]] Engine::Vector3 DirectionOf(float elevation, float azimuth) {
        const float e = elevation * kDegreesToRadians;
        const float a = azimuth * kDegreesToRadians;
        return Engine::Vector3(std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e));
    }
} // namespace

float DayCycle::WrapHour(float hour) {
    const float wrapped = std::fmod(hour, 24.0f);
    return wrapped < 0.0f ? wrapped + 24.0f : wrapped;
}

float DayCycle::ComputeCloudCoverage(std::uint32_t day) {
    std::uint32_t h = day * 2654435761u + 0x9E3779B9u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    const float random = static_cast<float>(h & 0xFFFFu) / 65535.0f;
    return kMinCloudCoverage + (kMaxCloudCoverage - kMinCloudCoverage) * random;
}

DayLighting DayCycle::ComputeLighting(float hour) {
    const float h = WrapHour(hour);
    DayLighting lighting;
    // 太陽: 日の出から日の入りまで、方位は東から南西へ、高さは正弦の弧。夜の間は地平の下を北回りで戻る
    const float dayLength = kSunsetHour - kSunriseHour;
    if (h >= kSunriseHour && h <= kSunsetHour) {
        const float t = (h - kSunriseHour) / dayLength;
        lighting.m_sunElevation = kNoonElevation * std::sin(kPi * t);
        lighting.m_sunAzimuth = kSunriseAzimuth + (kSunsetAzimuth - kSunriseAzimuth) * t;
    }
    else {
        const float nightLength = 24.0f - dayLength;
        const float t = (h > kSunsetHour ? h - kSunsetHour : h + 24.0f - kSunsetHour) / nightLength;
        lighting.m_sunElevation = -30.0f * std::sin(kPi * t);
        lighting.m_sunAzimuth = kSunsetAzimuth + (kSunriseAzimuth + 360.0f - kSunsetAzimuth) * t;
        lighting.m_sunAzimuth = std::fmod(lighting.m_sunAzimuth, 360.0f);
    }
    lighting.m_moonElevation = kMoonElevation;
    lighting.m_moonAzimuth = kMoonAzimuth;
    // 昼の明るさ: 太陽が地平の 4° 下で 0、10° 上で 1
    lighting.m_daylight = Saturate((lighting.m_sunElevation + 4.0f) / 14.0f);
    const float high = Saturate((lighting.m_sunElevation - 4.0f) / 26.0f);   // 高い太陽ほど白い
    const float visible = Saturate((lighting.m_sunElevation + 2.0f) / 8.0f); // 地平の下では光らない
    if (visible > 0.0f) {
        // 太陽が地平のすぐ下（光が消えかける間）でも、光は上から差す向きにする（下から照らさない）
        lighting.m_lightDirection = DirectionOf(std::max(lighting.m_sunElevation, 2.0f), lighting.m_sunAzimuth) * -1.0f;
        lighting.m_lightColor = kDuskColor + (kDayColor - kDuskColor) * high;
        lighting.m_lightIntensity = kDayIntensity * visible;
    }
    else {
        lighting.m_lightDirection = DirectionOf(kMoonElevation, kMoonAzimuth) * -1.0f;
        lighting.m_lightColor = kMoonColor;
        lighting.m_lightIntensity = kMoonIntensity;
    }
    lighting.m_exposure = kNightExposure + (kDayExposure - kNightExposure) * lighting.m_daylight;
    lighting.m_starIntensity = 1.0f - lighting.m_daylight;
    lighting.m_isMoonVisible = lighting.m_daylight < 0.5f;
    return lighting;
}
