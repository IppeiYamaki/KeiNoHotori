#include "Game/Day/DayClock.h"

#include <algorithm>
#include <cmath>

#include "Engine/Scene/Components/CameraComponent.h"
#include "Engine/Scene/Components/FireVolumeComponent.h"
#include "Engine/Scene/Components/LightComponent.h"
#include "Engine/Scene/Components/SkyComponent.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Scene/WetnessSystem.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Game/Camp/CampFire.h"
#include "Game/Day/DayCycle.h"

void DayClock::Setup(Engine::GameObjectHandle sun, Engine::GameObjectHandle camera, float hour, std::uint32_t day) {
    m_sun = sun;
    m_camera = camera;
    m_hour = DayCycle::WrapHour(hour);
    m_day = std::max(day, 1u);
}

void DayClock::SetHour(float hour) {
    m_hour = DayCycle::WrapHour(hour);
    m_appliedHour = -1.0f; // 次の Update で、すぐ当てる
}

void DayClock::AdvanceDay() {
    ++m_day;
}

void DayClock::SetWeatherOverride(std::optional<WeatherKind> kind) {
    m_weatherOverride = kind;
    m_weatherDay = 0;
    m_appliedHour = -1.0f;
}

void DayClock::RefreshWeather() {
    if (m_weatherDay == m_day) {
        return;
    }
    m_weatherDay = m_day;
    m_weather = m_weatherOverride.has_value() ? Weather::MakeDay(m_day, *m_weatherOverride) : Weather::ComputeDay(m_day);
    // 撮りで雨を決めた時は、どの時刻でも降っているようにする
    if (m_weatherOverride == WeatherKind::Rain) {
        m_weather.m_rainStartHour = -1.0f;
        m_weather.m_rainEndHour = 25.0f;
    }
}

float DayClock::ComputeLanternLevel(float hour) {
    const float h = DayCycle::WrapHour(hour);
    // 灯す時刻から明るくし、消す時刻の前から暗くする
    const float sinceOn = DayCycle::WrapHour(h - kLanternOnHour);
    const float untilOff = DayCycle::WrapHour(kLanternOffHour - h);
    const float litLength = DayCycle::WrapHour(kLanternOffHour - kLanternOnHour);
    if (sinceOn > litLength) {
        return 0.0f;
    }
    return std::clamp(std::min(sinceOn, untilOff) / kLanternFadeHours, 0.0f, 1.0f);
}

void DayClock::OnStart() {
    RefreshWeather();
    GetScene().GetWetness().SetRainIntensity(GetRainIntensity());
    Apply();
    ApplySunLight();
}

void DayClock::Update(float deltaTime) {
    const float before = m_hour;
    m_hour += std::max(deltaTime, 0.0f) * DayCycle::kHoursPerRealSecond * m_speedScale;
    if (m_hour >= 24.0f) {
        m_hour -= 24.0f;
        ++m_day; // 眠らずに夜を越えた（0:00 で日が替わる）
    }
    RefreshWeather();
    // 雨の強さは毎フレーム渡す（地形と Wetness が濡れる。w2）
    GetScene().GetWetness().SetRainIntensity(GetRainIntensity());
    if (before != m_hour) {
        Apply();
        ApplySunLight();
    }
}

void DayClock::ApplySunLight() {
    Engine::GameObject* const sun = GetScene().Resolve(m_sun);
    if (sun == nullptr) {
        return;
    }
    // 空の当て方（Apply）と同じ値を、刻まずに今の時刻で出す（天気の雲で日の光を弱める w1 も同じ）
    const DayLighting lighting = DayCycle::ComputeLighting(m_hour);
    const float overcast = Weather::ComputeOvercast(Weather::ComputeCloudCoverage(m_weather, m_hour));
    sun->GetTransform().SetLocalRotation(Engine::Quaternion::LookRotation(lighting.m_lightDirection, Engine::Vector3::Up()));
    Engine::LightComponent& light = sun->GetComponent<Engine::LightComponent>();
    light.SetColor(lighting.m_lightColor);
    light.SetIntensity(lighting.m_lightIntensity * (1.0f - Weather::kOvercastLightCut * overcast));
}

void DayClock::Apply() {
    const float stepped = std::floor(m_hour / kApplyStepHours) * kApplyStepHours;
    if (stepped == m_appliedHour && m_day == m_appliedDay) {
        return;
    }
    m_appliedHour = stepped;
    RefreshWeather();
    DayLighting lighting = DayCycle::ComputeLighting(stepped);
    // 天気: 雲の量で日の光と環境の光を弱める（w1）
    const float cloudCoverage = Weather::ComputeCloudCoverage(m_weather, stepped);
    const float overcast = Weather::ComputeOvercast(cloudCoverage);
    lighting.m_starIntensity *= 1.0f - overcast;
    Engine::Scene& scene = GetScene();
    // 平行光源（昼は太陽、夜は月の光）は ApplySunLight が毎フレーム当てる
    // 空（太陽の円は本当の太陽の向き。夜は月と星）と露出
    if (Engine::GameObject* const camera = scene.Resolve(m_camera)) {
        if (Engine::SkyComponent* const sky = camera->FindComponent<Engine::SkyComponent>()) {
            sky->SetSunDirectionOverrideEnabled(true);
            sky->SetSunElevation(lighting.m_sunElevation);
            sky->SetSunAzimuth(lighting.m_sunAzimuth);
            sky->SetMoonEnabled(lighting.m_isMoonVisible);
            sky->SetMoonElevation(lighting.m_moonElevation);
            sky->SetMoonAzimuth(lighting.m_moonAzimuth);
            sky->SetStarIntensity(lighting.m_starIntensity);
            // 雲の量は天気と時刻で替える（w1。前の段の d1 の日ごとの量を置き換えた）
            sky->SetCloudCoverage(cloudCoverage);
            if (m_baseEnvironmentIntensity < 0.0f) {
                m_baseEnvironmentIntensity = sky->GetEnvironmentIntensity(); // 川辺の Scene が決めた強さを元にする
            }
            sky->SetEnvironmentIntensity(m_baseEnvironmentIntensity * (1.0f - Weather::kOvercastEnvironmentCut * overcast));
        }
        if (Engine::CameraComponent* const cameraComponent = camera->FindComponent<Engine::CameraComponent>()) {
            cameraComponent->SetExposure(lighting.m_exposure);
        }
    }
    m_appliedDay = m_day;
    // ランタン（夕方に灯り、朝に消える。d3）
    if (Engine::GameObject* const lantern = scene.FindByName("CampLanternLight")) {
        lantern->GetComponent<Engine::LightComponent>().SetIntensity(kLanternIntensity * ComputeLanternLevel(stepped));
    }
    // たき火: 雨の間は炎と明かりを弱める（消しはしない。w5）
    const float fireRainScale = 1.0f - kRainFireDim * std::clamp(Weather::ComputeRainIntensity(m_weather, stepped) / Weather::kLightRainIntensity, 0.0f, 1.0f);
    if (Engine::GameObject* const fireLight = scene.FindByName("CampFireLight")) {
        if (CampFireLight* const component = fireLight->FindComponent<CampFireLight>()) {
            component->SetIntensityScale(fireRainScale);
        }
    }
    // たき火: 昼ほど明るくする（明るい景色の中で炎が薄く見えないように。FW12 の ApplyFireDaylight と同じ）
    if (Engine::GameObject* const fire = scene.FindByName("CampFireVolume")) {
        if (Engine::FireVolumeComponent* const component = fire->FindComponent<Engine::FireVolumeComponent>()) {
            Engine::FireVolumeRenderSettings settings = component->GetRenderSettings();
            settings.m_brightness = kNightFireBrightness * (1.0f + (kDayFireBrightnessScale - 1.0f) * lighting.m_daylight) * fireRainScale;
            // 煙は空の光を受けないので、空の明るさの分だけ、煙が受ける光の色を暗くする（夜も少しは見える）
            settings.m_smokeColor = Engine::Vector3(0.32f, 0.31f, 0.30f) * std::max(0.08f, lighting.m_daylight);
            component->SetRenderSettings(settings);
        }
    }
}
