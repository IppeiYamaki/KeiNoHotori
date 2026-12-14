#pragma once

#include <array>
#include <cstdint>

/// @brief 日の天気（計画 plan_weather.md の w1）。
enum class WeatherKind : std::uint8_t {
    Clear,  ///< 晴れ
    Cloudy, ///< 曇り
    Rain,   ///< 小雨の日（昼の途中だけ降る。降っていない間は曇り）
    Count,
};

/// @brief ある日の天気（Weather::ComputeDay が返す）。
struct DayWeather final {
    WeatherKind m_kind = WeatherKind::Clear;
    float m_rainStartHour = 0.0f; ///< 降り始めの時刻（時。小雨の日だけ意味がある）
    float m_rainEndHour = 0.0f;   ///< 降り終わりの時刻（時）
    float m_baseCloud = 0.3f;     ///< 降っていない間の雲の量（0〜1）
};

/// @brief 天気の決まり（日から天気を決め、時刻から雨の強さ・雲の量・光の弱め・釣れ方を決める。D3D12 にも Scene にも触れない CPU の値。w1・w6）。
/// @note  天気は日の番号の決まりの乱数で決まるので、セーブに残る日から、同じ天気に戻る。
namespace Weather {
    /// @brief 天気の割合（晴れ 55%・曇り 30%・小雨 15%。問 2 の A）。
    inline constexpr float kClearChance = 0.55f;
    inline constexpr float kCloudyChance = 0.30f;
    /// @brief 降り始めの時刻の幅（時）と、降る長さの幅（時。問 3 の A）と、上がり下がりの長さ（時）。
    inline constexpr float kRainStartMin = 9.0f;
    inline constexpr float kRainStartMax = 14.0f;
    inline constexpr float kRainLengthMin = 2.0f;
    inline constexpr float kRainLengthMax = 4.0f;
    inline constexpr float kRainFadeHours = 0.5f;
    /// @brief 小雨の一番強い時の、雨の強さ（FW12 の濡れの仕組みの 0〜1）。
    inline constexpr float kLightRainIntensity = 0.55f;
    /// @brief 降っている間の雲の量。
    inline constexpr float kRainCloud = 0.92f;
    /// @brief 一番曇った時の、日の光の弱めと、空からの環境の光の弱めの割合（雲の空は白く明るいので、環境の光も抑えて、濡れた地面が白く光りすぎないようにする）。
    inline constexpr float kOvercastLightCut = 0.6f;
    inline constexpr float kOvercastEnvironmentCut = 0.4f;
    /// @brief 当たりの間隔の倍率（曇り 0.8、降っている間 0.65。問 4 の A）。
    inline constexpr float kCloudyBiteScale = 0.8f;
    inline constexpr float kRainBiteScale = 0.65f;
    /// @brief 天気の名前（手帳の記録に出す）。
    inline constexpr std::array<const wchar_t*, 3> kNames = { L"晴れ", L"曇り", L"雨" };

    /// @brief いつも晴れにする日（1 日目。初めて遊ぶ人が、まず晴れの川を見る。手の確かめの問 13 の A）。
    inline constexpr std::uint32_t kAlwaysClearDay = 1;
    /// @brief その日の天気（同じ日はいつも同じ。kAlwaysClearDay は晴れ）。
    [[nodiscard]] DayWeather ComputeDay(std::uint32_t day);
    /// @brief 天気を決めて、その日の時刻などを決める（確かめの撮りで天気を替える時に使う）。
    [[nodiscard]] DayWeather MakeDay(std::uint32_t day, WeatherKind kind);
    /// @brief 時刻の雨の強さ（0〜kLightRainIntensity）。
    [[nodiscard]] float ComputeRainIntensity(const DayWeather& weather, float hour);
    /// @brief 時刻の雲の量（0〜1。降る前後はなめらかに替わる）。
    [[nodiscard]] float ComputeCloudCoverage(const DayWeather& weather, float hour);
    /// @brief 雲の量の曇りの度合い（0 が晴れ、1 が一番曇った）。光の弱めに使う。
    [[nodiscard]] float ComputeOvercast(float cloudCoverage);
    /// @brief 時刻の、当たりの間隔に掛ける倍率（1 が晴れ）。
    [[nodiscard]] float ComputeBiteIntervalScale(const DayWeather& weather, float hour);
    /// @brief 時刻の天気の番号（手帳の記録。0 晴れ、1 曇り、2 雨。小雨の日の降っていない間は曇り）。
    [[nodiscard]] std::uint8_t ClassifyNow(const DayWeather& weather, float hour);
} // namespace Weather
