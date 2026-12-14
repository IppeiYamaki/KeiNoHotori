#include "Game/Day/WeatherEffects.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

#include "Engine/Scene/Components/AudioSource.h"
#include "Engine/Scene/Components/ParticleEmitter.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/Day/DayClock.h"
#include "Game/Day/Weather.h"

namespace {
    /// @brief 筋の落ちる速さ（m/s）と寿命（秒）と、板の 1 辺（m。絵の真ん中の細い線が筋になる。棒に見えないように短くする）。
    constexpr float kFallSpeedMin = 10.0f;
    constexpr float kFallSpeedMax = 12.0f;
    constexpr float kLifetimeMin = 1.0f;
    constexpr float kLifetimeMax = 1.3f;
    constexpr float kStreakSize = 0.32f;
    /// @brief 筋の色（白に近い灰。薄く見せる）。
    const Engine::Vector4 kStreakColor(0.82f, 0.86f, 0.90f, 0.30f);
    /// @brief 上下を向いた時に薄くする度合い（カメラの前の向きの y の大きさ。始まり・終わりと、一番薄くする割合）。
    constexpr float kPitchFadeStart = 0.25f;
    constexpr float kPitchFadeEnd = 0.75f;
    constexpr float kPitchFadeAmount = 0.75f;
    /// @brief 雨よけの上の出口を止める、雨よけの四角を広げる幅（m。出口の球の半径より少し小さくし、縁の外に雨の無い帯を作りすぎない）。
    constexpr float kShelterGrow = 1.2f;
    /// @brief 雨よけの出入りで音を替える速さ（毎秒）。
    constexpr float kShelterBlendRate = 2.5f;

    Engine::AudioSource& AddLoop(Engine::GameObject& object, const std::shared_ptr<const Engine::SoundClip>& clip) {
        Engine::AudioSource& source = object.AddComponent<Engine::AudioSource>();
        source.SetClip(clip);
        source.SetSpatial(false);
        source.SetLooping(true);
        source.SetVolume(0.0f);
        source.SetPlayOnStart(clip != nullptr);
        return source;
    }

    void SetVolume(Engine::Scene& scene, Engine::GameObjectHandle handle, float volume) {
        if (Engine::GameObject* const object = scene.Resolve(handle)) {
            object->GetComponent<Engine::AudioSource>().SetVolume(volume);
        }
    }
} // namespace

bool WeatherEffects::Shelter::ContainsFootprint(const Engine::Vector3& point, float grow) const {
    const float dx = point.x - m_center.x;
    const float dz = point.z - m_center.z;
    const float c = std::cos(m_yaw);
    const float s = std::sin(m_yaw);
    return std::abs(dx * c - dz * s) <= m_halfX + grow && std::abs(dx * s + dz * c) <= m_halfZ + grow;
}

bool WeatherEffects::Shelter::Contains(const Engine::Vector3& point) const {
    const float dx = point.x - m_center.x;
    const float dz = point.z - m_center.z;
    const float c = std::cos(m_yaw);
    const float s = std::sin(m_yaw);
    // 左右の向き yaw の局所の軸へ（+Z が前、+X が右。Quaternion::FromEuler(0, yaw, 0) と同じ回り）
    const float localX = dx * c - dz * s;
    const float localZ = dx * s + dz * c;
    return std::abs(localX) <= m_halfX && std::abs(localZ) <= m_halfZ && point.y <= m_center.y + m_roofHeight;
}

void WeatherEffects::Setup(Engine::GameObjectHandle dayClock, Engine::GameObjectHandle camera, std::shared_ptr<Engine::Texture> streak,
    std::shared_ptr<const Engine::SoundClip> rain, std::shared_ptr<const Engine::SoundClip> rainOnShelter) {
    m_dayClock = dayClock;
    m_camera = camera;
    Engine::Scene& scene = GetScene();
    // 降る筋: 格子に並べた小さな出口（雨よけの上の出口だけ止められるように、1 つの大きな出口にしない）。
    // 局所の +Y を下へ向け（X の周りに半回り）、まっすぐ下へ出す。始めは出さない
    for (int i = 0; i < kGridCount * kGridCount; ++i) {
        Engine::GameObject& emitterObject = scene.CreateObject("RainStreaks" + std::to_string(i));
        emitterObject.GetTransform().SetLocalRotation(Engine::Quaternion::FromEuler(3.14159265f, 0.0f, 0.0f));
        Engine::ParticleEmitter& emitter = emitterObject.AddComponent<Engine::ParticleEmitter>();
        emitter.SetMaxParticles(kMaxParticlesPerCell);
        emitter.SetEmissionRate(0.0f);
        emitter.SetLifetime(kLifetimeMin, kLifetimeMax);
        emitter.SetSpeed(kFallSpeedMin, kFallSpeedMax);
        emitter.SetConeAngle(0.0f);
        emitter.SetSpawnRadius(kCellSpawnRadius);
        emitter.SetStartSize(kStreakSize);
        emitter.SetEndSize(kStreakSize);
        emitter.SetStartColor(kStreakColor);
        emitter.SetEndColor(kStreakColor);
        emitter.SetBlendMode(Engine::ParticleBlendMode::AlphaBlend);
        emitter.SetTexture(streak);
        emitter.SetSeed(20261127u + static_cast<std::uint32_t>(i) * 7919u);
        m_emitters.push_back(emitterObject.GetHandle());
    }
    // 雨の音（2D のループ。始めは音量 0）
    Engine::GameObject& rainObject = scene.CreateObject("RainSound");
    AddLoop(rainObject, rain);
    m_rainSound = rainObject.GetHandle();
    Engine::GameObject& roofObject = scene.CreateObject("RainRoofSound");
    AddLoop(roofObject, rainOnShelter);
    m_roofSound = roofObject.GetHandle();
}

void WeatherEffects::SetAmbience(std::shared_ptr<const Engine::SoundClip> wind, Engine::GameObjectHandle fireSizzle) {
    Engine::GameObject& windObject = GetScene().CreateObject("WindSound");
    AddLoop(windObject, wind);
    m_windSound = windObject.GetHandle();
    m_fireSizzle = fireSizzle;
}

void WeatherEffects::Update(float deltaTime) {
    Engine::Scene& scene = GetScene();
    const Engine::GameObject* const clockObject = scene.Resolve(m_dayClock);
    const DayClock* const clock = clockObject != nullptr ? clockObject->FindComponent<DayClock>() : nullptr;
    const float rain = clock != nullptr ? clock->GetRainIntensity() : 0.0f;
    const float level = std::clamp(rain / Weather::kLightRainIntensity, 0.0f, 1.0f);
    const Engine::GameObject* const camera = scene.Resolve(m_camera);
    const Engine::Vector3 eye = camera != nullptr ? camera->GetTransform().GetWorldPosition() : Engine::Vector3();
    // 雨よけの下か（出入りでなめらかに替える）
    const bool isSheltered = m_shelter.has_value() && m_shelter->Contains(eye);
    const float target = isSheltered ? 1.0f : 0.0f;
    const float step = std::max(deltaTime, 0.0f) * kShelterBlendRate;
    m_shelterBlend = m_shelterBlend < target ? std::min(m_shelterBlend + step, target) : std::max(m_shelterBlend - step, target);
    // 降る筋: 格子はワールドに合わせて刻み（歩いても出口の並びが揺れない）、カメラの周りに置く。雨よけの上の出口は止める（タープの下に筋を降らせない）。
    // 板はいつも画面を向くので、見上げ・見下ろすほど筋が斜めに見える。上下を向くほど薄くする
    const float pitch = camera != nullptr ? std::abs(camera->GetTransform().Forward().y) : 0.0f;
    const float pitchFade = 1.0f - kPitchFadeAmount * std::clamp((pitch - kPitchFadeStart) / (kPitchFadeEnd - kPitchFadeStart), 0.0f, 1.0f);
    const Engine::Vector4 color(kStreakColor.x, kStreakColor.y, kStreakColor.z, kStreakColor.w * pitchFade);
    const float baseX = std::round(eye.x / kCellSpacing) * kCellSpacing;
    const float baseZ = std::round(eye.z / kCellSpacing) * kCellSpacing;
    const float rate = kMaxEmissionRate * level / static_cast<float>(kGridCount * kGridCount);
    for (int i = 0; i < static_cast<int>(m_emitters.size()); ++i) {
        Engine::GameObject* const emitterObject = scene.Resolve(m_emitters[static_cast<std::size_t>(i)]);
        if (emitterObject == nullptr) {
            continue;
        }
        const float offset = static_cast<float>(kGridCount - 1) * 0.5f;
        const Engine::Vector3 cell(baseX + (static_cast<float>(i % kGridCount) - offset) * kCellSpacing, eye.y + kEmitterHeight,
            baseZ + (static_cast<float>(i / kGridCount) - offset) * kCellSpacing);
        const bool isOverShelter = m_shelter.has_value() && m_shelter->ContainsFootprint(cell, kShelterGrow);
        emitterObject->GetTransform().SetLocalPosition(cell);
        Engine::ParticleEmitter& emitter = emitterObject->GetComponent<Engine::ParticleEmitter>();
        emitter.SetEmissionRate(isOverShelter ? 0.0f : rate);
        emitter.SetStartColor(color);
        emitter.SetEndColor(color);
    }
    SetVolume(scene, m_rainSound, kRainVolume * level * (1.0f - 0.6f * m_shelterBlend));
    SetVolume(scene, m_roofSound, kShelterVolume * level * m_shelterBlend);
    SetVolume(scene, m_windSound, kWindVolume + kWindRainVolume * level);
    SetVolume(scene, m_fireSizzle, kFireSizzleVolume * level);
}
