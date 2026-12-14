#include "Game/River/RiverAmbience.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

#include "Engine/Scene/Components/AudioSource.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Game/SceneryTuning.h"

namespace {
    /// @brief 置き場所の倍率とつまみの音量を掛けた、0〜1 の音量。
    [[nodiscard]] float ComputeVolume(float spotVolume, const SceneryTuning* tuning) {
        const float scale = tuning != nullptr ? tuning->m_riverVolume : SceneryTuning{}.m_riverVolume;
        return std::clamp(spotVolume * scale, 0.0f, 1.0f);
    }
} // namespace

void RiverAmbience::Setup(const std::vector<RiverSoundSpot>& spots, std::shared_ptr<const Engine::SoundClip> clip, const SceneryTuning* tuning) {
    m_tuning = tuning;
    if (clip == nullptr) {
        return;
    }
    Engine::Scene& scene = GetScene();
    for (std::size_t i = 0; i < spots.size(); ++i) {
        const RiverSoundSpot& spot = spots[i];
        Engine::GameObject& object = scene.CreateObject("RiverSound" + std::to_string(i));
        object.GetTransform().SetParent(&GetGameObject().GetTransform(), false);
        object.GetTransform().SetLocalPosition(Engine::Vector3(spot.m_x, spot.m_y, spot.m_z));
        Engine::AudioSource& source = object.AddComponent<Engine::AudioSource>();
        source.SetClip(clip);
        source.SetSpatial(true);
        source.SetLooping(true);
        source.SetDistanceRange(kMinDistance, kMaxDistance);
        source.SetVolume(ComputeVolume(spot.m_volume, m_tuning));
        source.SetPlayOnStart(true);
        m_emitters.push_back({ object.GetHandle(), spot.m_volume });
    }
}

void RiverAmbience::Update([[maybe_unused]] float deltaTime) {
    // つまみの川の音量を当てる（変わったときだけ書く）
    Engine::Scene& scene = GetScene();
    for (const Emitter& emitter : m_emitters) {
        Engine::GameObject* const object = scene.Resolve(emitter.m_object);
        Engine::AudioSource* const source = object != nullptr ? object->FindComponent<Engine::AudioSource>() : nullptr;
        if (source == nullptr) {
            continue;
        }
        const float volume = ComputeVolume(emitter.m_volume, m_tuning);
        if (source->GetVolume() != volume) {
            source->SetVolume(volume);
        }
    }
}
