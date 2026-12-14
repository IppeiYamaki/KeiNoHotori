#pragma once

#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Game/Day/Weather.h"
#include "Game/River/ValleyData.h"

/// @brief 川を覆う霧の箱 1 つ（朝の川霧の m1）。
struct MistBox final {
    Engine::Vector3 m_center;   ///< 箱の真ん中（ワールド）
    float m_width = 0.0f;       ///< 川を横切る向きの長さ（m）
    float m_length = 0.0f;      ///< 川に沿う向きの長さ（m）
    float m_yaw = 0.0f;         ///< 川に沿う向き（ラジアン。0 で +Z、正で +X の側）
    float m_waterLevel = 0.0f;  ///< 箱の下の水面の高さ
};

/// @brief 朝の川霧（計画 plan_mist.md。空の GameObject に付ける）。
/// @note  川沿いに FW12 の FogVolumeComponent の箱を並べ（m1）、FW12 の高さの霧（WeatherSystem）を薄く足す（m2）。濃さは DayClock の時刻と天気で決める（m3）。
///        高さの霧の基準の高さは、カメラに一番近い箱の水面の高さを、なめらかに追う。
class MorningMist final : public Engine::Component {
public:
    /// @brief 箱を拾う間（m）、箱の長さ・高さ（m）、両岸へ広げる幅（m）、水面より下げる底（m）。
    static constexpr float kBoxSpacing = 12.0f;
    static constexpr float kBoxLength = 16.0f;
    static constexpr float kBoxHeight = 6.0f;
    static constexpr float kBankMargin = 8.0f;
    static constexpr float kBoxSink = 0.5f;
    /// @brief 一番濃い時の、箱の濃さ（1/m）と高さの霧の濃さ（1/m）。上への落ち方（1/m）と、縁のやわらかさ。
    static constexpr float kBoxDensity = 0.06f;
    static constexpr float kHeightFogDensity = 0.008f;
    static constexpr float kBoxHeightFalloff = 0.5f;
    static constexpr float kHeightFogFalloff = 0.25f;
    static constexpr float kEdgeSoftness = 0.6f;
    /// @brief 霧が出始める・一番濃くなる・薄れ始める時刻（時）と、晴れ・曇りで消え終わる時刻（時）と、雨の日に一日中残る割合。
    static constexpr float kStartHour = 4.5f;
    static constexpr float kPeakHour = 6.0f;
    static constexpr float kFadeStartHour = 6.5f;
    static constexpr float kClearEndHour = 8.5f;
    static constexpr float kCloudyEndHour = 10.0f;
    static constexpr float kRainLevel = 0.35f;
    /// @brief 雨の日に霧を残す時刻（時。夜は無し）。
    static constexpr float kRainFromHour = 5.0f;
    static constexpr float kRainToHour = 19.0f;

    /// @brief 川沿いの霧の箱を拾う（谷の水のある所の行を kBoxSpacing おきに見て、水の幅の真ん中に箱を置く。向きは次の箱へ）。
    [[nodiscard]] static std::vector<MistBox> ComputeBoxes(const ValleyData& data);
    /// @brief 時刻と天気から、霧の濃さの割合（0〜1）。
    [[nodiscard]] static float ComputeLevel(float hour, const DayWeather& weather);

    /// @brief 箱を作り、カメラと時刻の持ち主を決める（AddComponent の直後に呼ぶ）。
    void Setup(const ValleyData& data, Engine::GameObjectHandle camera, Engine::GameObjectHandle dayClock);

private:
    void Update(float deltaTime) override;

    struct Box final {
        Engine::GameObjectHandle m_object;
        MistBox m_box;
    };
    std::vector<Box> m_boxes;
    Engine::GameObjectHandle m_camera;
    Engine::GameObjectHandle m_dayClock;
    float m_baseHeight = 0.0f;   ///< 高さの霧の基準の高さ（なめらかに追う値）
    bool m_hasBaseHeight = false;
    float m_appliedLevel = -1.0f; ///< 最後に当てた濃さの割合
};
