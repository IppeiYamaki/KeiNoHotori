#pragma once

#include <cstdint>

#include "Engine/Utility/Math/Vector3.h"

/// @brief ある時刻の光と空（DayCycle::ComputeLighting が返す）。
struct DayLighting final {
    Engine::Vector3 m_lightDirection;  ///< 平行光源の光の進む向き（昼は太陽、夜は月から。単位の向き）
    Engine::Vector3 m_lightColor;      ///< 平行光源の色
    float m_lightIntensity = 0.0f;     ///< 平行光源の強さ
    float m_sunElevation = 0.0f;       ///< 太陽の高さ（度。地平の下は負）
    float m_sunAzimuth = 0.0f;         ///< 太陽の方位（度。0 が北（+Z）、90 が東（+X））
    float m_moonElevation = 0.0f;      ///< 月の高さ（度）
    float m_moonAzimuth = 0.0f;        ///< 月の方位（度）
    float m_daylight = 0.0f;           ///< 昼の明るさ（0 が夜、1 が昼。露出・星・炎の明るさに使う）
    float m_exposure = 1.0f;           ///< カメラの露出（FW12 に自動の露出が無いので、時刻で決める）
    float m_starIntensity = 0.0f;      ///< 星の明るさ（0〜1）
    bool m_isMoonVisible = false;      ///< 月を出すか
};

/// @brief 1 日の流れの決まり（時刻から、太陽・月・光・露出・雲の量を決める。D3D12 にも Scene にも触れない CPU の値。計画 plan_day.md の d1・d2）。
/// @note  時刻は 0〜24 の時間（例: 6.5 は 6:30）。日は 1 から数える。
class DayCycle final {
public:
    /// @brief 1 日の長さ（実の秒。約 48 分。問 1 の A）。
    static constexpr float kDayRealSeconds = 48.0f * 60.0f;
    /// @brief 実の 1 秒で進む時間（時）。
    static constexpr float kHoursPerRealSecond = 24.0f / kDayRealSeconds;
    /// @brief 日の出と日の入りの時刻（時。朝は東の尾根から昇り、夕方は南西の峡谷へ沈む）。
    static constexpr float kSunriseHour = 5.5f;
    static constexpr float kSunsetHour = 18.5f;
    /// @brief 日の出と日の入りの方位（度）と、真昼の太陽の高さ（度）。
    static constexpr float kSunriseAzimuth = 90.0f;
    static constexpr float kSunsetAzimuth = 230.0f;
    static constexpr float kNoonElevation = 58.0f;
    /// @brief 月の高さと方位（度。夜の間は動かさない）。
    static constexpr float kMoonElevation = 38.0f;
    static constexpr float kMoonAzimuth = 160.0f;
    /// @brief 昼と夜の露出（夜は 2.4 から下げた。ユーザーの言葉「夜はもう少し真っ暗でもいい」。計画 plan_settings_look.md の S3 の始めの値）。
    static constexpr float kDayExposure = 1.1f;
    static constexpr float kNightExposure = 1.5f;
    /// @brief 雲の量の幅（日ごとにこの間で決める。問 2 の A）。
    static constexpr float kMinCloudCoverage = 0.2f;
    static constexpr float kMaxCloudCoverage = 0.6f;
    /// @brief 始めの時刻（セーブが無いとき。拠点の朝）。
    static constexpr float kStartHour = 6.5f;
    /// @brief テントで眠れる時刻の始まりと終わり（時。夕方 17 時から夜 4 時まで）と、眠った後に起きる時刻（夜明け前。d4）。
    static constexpr float kSleepStartHour = 17.0f;
    static constexpr float kSleepEndHour = 4.0f;
    static constexpr float kWakeHour = 5.5f;

    /// @brief その時刻にテントで眠れるか。
    [[nodiscard]] static bool CanSleep(float hour) {
        const float h = WrapHour(hour);
        return h >= kSleepStartHour || h < kSleepEndHour;
    }

    /// @brief 日ごとの雲の量（同じ日はいつも同じ）。
    [[nodiscard]] static float ComputeCloudCoverage(std::uint32_t day);
    /// @brief 時刻の光と空。
    [[nodiscard]] static DayLighting ComputeLighting(float hour);
    /// @brief 時刻を 0〜24 に収める。
    [[nodiscard]] static float WrapHour(float hour);
};
