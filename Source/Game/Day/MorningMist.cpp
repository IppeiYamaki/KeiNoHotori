#include "Game/Day/MorningMist.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

#include "Engine/Scene/Components/FogVolumeComponent.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Scene/WeatherSystem.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Game/Day/DayClock.h"

namespace {
    /// @brief 霧の色（少し青みの白。見た目の色）と、高さの霧の基準の高さがカメラの近くの水面を追う速さ（1/秒）。
    const Engine::Vector3 kMistTint(0.88f, 0.92f, 0.96f);
    constexpr float kBaseHeightFollowRate = 0.5f;
} // namespace

void MorningMist::Setup(const ValleyData& data, Engine::GameObjectHandle camera, Engine::GameObjectHandle dayClock) {
    m_camera = camera;
    m_dayClock = dayClock;
    Engine::Scene& scene = GetScene();
    const std::vector<MistBox> boxes = ComputeBoxes(data);
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        Engine::GameObject& object = scene.CreateObject("RiverMist" + std::to_string(i));
        object.GetTransform().SetLocalPosition(boxes[i].m_center);
        object.GetTransform().SetLocalRotation(Engine::Quaternion::FromEuler(0.0f, boxes[i].m_yaw, 0.0f));
        Engine::FogVolumeComponent& fog = object.AddComponent<Engine::FogVolumeComponent>();
        fog.SetSize(Engine::Vector3(boxes[i].m_width, kBoxHeight, boxes[i].m_length));
        fog.SetDensity(0.0f);
        fog.SetEdgeSoftness(kEdgeSoftness);
        fog.SetHeightFalloff(kBoxHeightFalloff);
        m_boxes.push_back({ object.GetHandle(), boxes[i] });
    }
}

void MorningMist::Update(float deltaTime) {
    Engine::Scene& scene = GetScene();
    const Engine::GameObject* const clockObject = scene.Resolve(m_dayClock);
    const DayClock* const clock = clockObject != nullptr ? clockObject->FindComponent<DayClock>() : nullptr;
    const float level = clock != nullptr ? ComputeLevel(clock->GetHour(), clock->GetWeather()) : 0.0f;
    // 箱の濃さ（変わった時だけ当てる。0 の間は霧の箱を描く入力に入れない）
    if (std::abs(level - m_appliedLevel) > 1e-4f) {
        for (const Box& box : m_boxes) {
            if (Engine::GameObject* const object = scene.Resolve(box.m_object)) {
                object->GetComponent<Engine::FogVolumeComponent>().SetDensity(kBoxDensity * level);
                object->SetActive(level > 1e-3f);
            }
        }
        m_appliedLevel = level;
    }
    // 高さの霧: 基準の高さは、カメラに一番近い箱の水面を、なめらかに追う
    Engine::WeatherSystem& weather = scene.GetWeather();
    if (const Engine::GameObject* const camera = scene.Resolve(m_camera); camera != nullptr && !m_boxes.empty()) {
        const Engine::Vector3 eye = camera->GetTransform().GetWorldPosition();
        float nearest = std::numeric_limits<float>::max();
        float target = m_baseHeight;
        for (const Box& box : m_boxes) {
            const float distance = std::hypot(box.m_box.m_center.x - eye.x, box.m_box.m_center.z - eye.z);
            if (distance < nearest) {
                nearest = distance;
                target = box.m_box.m_waterLevel;
            }
        }
        if (!m_hasBaseHeight) {
            m_baseHeight = target;
            m_hasBaseHeight = true;
        }
        m_baseHeight += (target - m_baseHeight) * (1.0f - std::exp(-kBaseHeightFollowRate * std::max(deltaTime, 0.0f)));
        weather.SetFogBaseHeight(m_baseHeight);
    }
    weather.SetFogDensity(kHeightFogDensity * level);
    weather.SetFogHeightFalloff(kHeightFogFalloff);
    weather.SetFogTint(kMistTint);
}
