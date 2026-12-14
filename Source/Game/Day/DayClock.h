#pragma once

#include <cstdint>
#include <optional>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Game/Day/Weather.h"

/// @brief 1 日の時刻を進め、太陽と月の光・空・露出・たき火の明るさを時刻に合わせる（空の GameObject に付ける。計画 plan_day.md の d2）。
/// @note  1 日は約 48 分（DayCycle::kDayRealSeconds）。空の太陽と環境の光の作り直しは重いので、空・露出・たき火・ランタンは 1 分（ゲームの時刻）ごとに当てる。
///        平行光源（影を落とす太陽・月の光）の向き・強さ・色は、毎フレームなめらかに当てる（1 分ごとだと、影が実の約 2 秒ごとに跳ぶ。手の確かめの問い）。
class DayClock final : public Engine::Component {
public:
    /// @brief 光と空を当てる刻み（ゲームの時刻の時。1 分）。
    static constexpr float kApplyStepHours = 1.0f / 60.0f;
    /// @brief 夜のたき火の明るさ（体積の火の明るさの倍率。FW12 の見本の夜の値）と、昼に掛ける倍率。
    static constexpr float kNightFireBrightness = 32.0f;
    static constexpr float kDayFireBrightnessScale = 4.0f;
    /// @brief 一番強い雨の間に、たき火の炎と明かりを弱める割合（w5）。
    static constexpr float kRainFireDim = 0.4f;
    /// @brief ランタンを灯す時刻と消す時刻（時）と、灯った時の強さ（d3）と、点いたり消えたりする間（時。ゆっくり明るくする）。
    static constexpr float kLanternOnHour = 17.5f;
    static constexpr float kLanternOffHour = 6.0f;
    static constexpr float kLanternIntensity = 1.8f;
    static constexpr float kLanternFadeHours = 0.25f;

    /// @brief 時刻のランタンの明るさの割合（0〜1）。
    [[nodiscard]] static float ComputeLanternLevel(float hour);

    /// @brief 当てる先と、始めの時刻を決める（AddComponent の直後に呼ぶ）。
    /// @param sun    平行光源の GameObject（昼は太陽、夜は月の光）
    /// @param camera カメラの GameObject（SkyComponent と CameraComponent が付いている）
    /// @param hour   始めの時刻（時）
    /// @param day    始めの日（1 から）
    void Setup(Engine::GameObjectHandle sun, Engine::GameObjectHandle camera, float hour, std::uint32_t day);

    [[nodiscard]] float GetHour() const { return m_hour; }
    [[nodiscard]] std::uint32_t GetDay() const { return m_day; }
    /// @brief 時刻を替える（眠った後の朝、確かめのつまみ。日は替えない）。
    void SetHour(float hour);
    /// @brief 次の日へ進める（眠った後。雲の量も替わる）。
    void AdvanceDay();
    /// @brief 時刻の進む速さの倍率（1 がふだん。椅子で早送りする時に上げる）。
    void SetSpeedScale(float scale) { m_speedScale = scale; }
    [[nodiscard]] float GetSpeedScale() const { return m_speedScale; }
    /// @brief 今日の天気（w1）。
    [[nodiscard]] const DayWeather& GetWeather() const { return m_weather; }
    /// @brief 今の雨の強さ（0〜Weather::kLightRainIntensity。w2〜w5 が読む）。
    [[nodiscard]] float GetRainIntensity() const { return Weather::ComputeRainIntensity(m_weather, m_hour); }
    /// @brief 天気を決めて替える（撮りの道具の G01_SHOT_WEATHER。std::nullopt で日の天気に戻す。日が替わっても続く）。
    void SetWeatherOverride(std::optional<WeatherKind> kind);

private:
    void OnStart() override;
    void Update(float deltaTime) override;

    /// @brief 今の時刻の空・露出・たき火・ランタンを当てる（1 分ごと）。
    void Apply();
    /// @brief 今の時刻の平行光源の向き・強さ・色を当てる（毎フレーム）。
    void ApplySunLight();
    /// @brief 日が替わったら、その日の天気を決め直す。
    void RefreshWeather();

    Engine::GameObjectHandle m_sun;
    Engine::GameObjectHandle m_camera;
    float m_hour = 6.5f;
    std::uint32_t m_day = 1;
    float m_speedScale = 1.0f;
    float m_appliedHour = -1.0f;      ///< 最後に当てた時刻（刻みに丸めた値。負ならまだ）
    std::uint32_t m_appliedDay = 0;   ///< 最後に雲を当てた日
    DayWeather m_weather;             ///< 今日の天気（w1）
    std::uint32_t m_weatherDay = 0;   ///< m_weather を決めた日（0 ならまだ）
    std::optional<WeatherKind> m_weatherOverride; ///< 決めた天気（撮りの道具）
    float m_baseEnvironmentIntensity = -1.0f;      ///< 空の環境の光の元の強さ（負ならまだ読んでいない）
};
