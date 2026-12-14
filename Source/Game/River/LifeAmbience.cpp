#include "Game/River/LifeAmbience.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include "Engine/Scene/Components/AudioSource.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Game/Day/DayClock.h"
#include "Game/Day/DayCycle.h"

void LifeAmbience::Setup(const std::vector<Spot>& spots, const std::vector<std::shared_ptr<const Engine::SoundClip>>& clips, Engine::GameObjectHandle dayClock) {
    m_dayClock = dayClock;
    Engine::Scene& scene = GetScene();
    std::size_t birdLoops = 0;
    for (std::size_t i = 0; i < spots.size(); ++i) {
        const Spot& spot = spots[i];
        const auto voice = static_cast<std::size_t>(spot.m_voice);
        if (voice >= clips.size() || clips[voice] == nullptr) {
            continue;
        }
        if (spot.m_voice == LifeVoice::Birds && birdLoops >= kBirdLoopCount) {
            continue; // 同じ録音を何か所でも重ねない（plan_bird_calls.md の Q1 A）
        }
        Engine::GameObject& object = scene.CreateObject("LifeVoice" + std::to_string(i));
        object.GetTransform().SetLocalPosition(spot.m_position);
        Engine::AudioSource& source = object.AddComponent<Engine::AudioSource>();
        source.SetClip(clips[voice]);
        source.SetSpatial(true);
        source.SetLooping(true);
        if (spot.m_voice == LifeVoice::Birds) {
            source.SetDistanceRange(kBirdMinDistance, kBirdMaxDistance);
        }
        else {
            source.SetDistanceRange(kMinDistance, kMaxDistance);
        }
        source.SetVolume(0.0f);
        source.SetPlayOnStart(true);
        m_emitters.push_back({ object.GetHandle(), spot.m_voice });
        if (spot.m_voice == LifeVoice::Birds) {
            ++birdLoops;
        }
    }
    for (const Spot& spot : spots) {
        if (spot.m_voice == LifeVoice::Birds) {
            m_callSpots.push_back(spot.m_position);
        }
    }
    Engine::GameObject& callObject = scene.CreateObject("LifeCall");
    Engine::AudioSource& callSource = callObject.AddComponent<Engine::AudioSource>();
    callSource.SetSpatial(true);
    callSource.SetDistanceRange(kBirdMinDistance, kBirdMaxDistance);
    m_callObject = callObject.GetHandle();
}

void LifeAmbience::AddOccasionalCall(OccasionalCall call) {
    CallRhythm rhythm(call.m_pattern, 0x9E3779B9u * static_cast<std::uint32_t>(m_calls.size() + 1)); // 声ごとに違う種
    m_calls.push_back(CallState{ std::move(call), rhythm });
}

float LifeAmbience::NextRandom() {
    m_random = m_random * 1664525u + 1013904223u;
    return static_cast<float>(m_random >> 8) / static_cast<float>(1u << 24);
}

void LifeAmbience::Update(float deltaTime) {
    Engine::Scene& scene = GetScene();
    const Engine::GameObject* const clockObject = scene.Resolve(m_dayClock);
    const DayClock* const clock = clockObject != nullptr ? clockObject->FindComponent<DayClock>() : nullptr;
    const float hour = clock != nullptr ? clock->GetHour() : DayCycle::kStartHour;
    const Engine::GameObject* const listener = scene.Resolve(m_listener);
    std::size_t birdIndex = 0;
    // 鳥のループは、にぎやかな時と静かな時を交互にする（朝 5〜10 時は静かな時を半分に。plan_bird_calls.md の Q1 A）
    const float chorus = m_chorus.Advance(deltaTime, Window(hour, 5.0f, 10.0f, 0.5f) > 0.0f ? 0.5f : 1.0f);
    for (const Emitter& emitter : m_emitters) {
        if (Engine::GameObject* const object = scene.Resolve(emitter.m_object)) {
            // 鳥のループは、聞く人の周りの遠くの木の上に、決まった向きで並べる（向きは世界に固定。振り向くと左右が入れ替わる）
            if (emitter.m_voice == LifeVoice::Birds && listener != nullptr) {
                const float angle = 2.39996f * static_cast<float>(birdIndex) + 0.3f;
                const float distance = kBirdNearDistance + (kBirdFarDistance - kBirdNearDistance) * static_cast<float>(birdIndex % 3) * 0.5f;
                const Engine::Vector3 eye = listener->GetTransform().GetWorldPosition();
                object->GetTransform().SetLocalPosition(eye + Engine::Vector3(std::sin(angle) * distance, kBirdHeight, std::cos(angle) * distance));
                ++birdIndex;
            }
            if (Engine::AudioSource* const source = object->FindComponent<Engine::AudioSource>()) {
                const float volume = emitter.m_voice == LifeVoice::Birds ? kBirdLoopVolume * chorus : kVolume;
                source->SetVolume(volume * ComputeLevel(emitter.m_voice, hour));
            }
        }
    }
    // 時々鳴く声（時刻の窓の中だけ、鳴く時と黙る時を交互に）
    Engine::GameObject* const callObject = scene.Resolve(m_callObject);
    for (CallState& state : m_calls) {
        const OccasionalCall& call = state.m_call;
        if (Window(hour, call.m_fromHour, call.m_toHour, 0.25f) <= 0.0f || call.m_clips.empty() || m_callSpots.empty() || callObject == nullptr) {
            continue;
        }
        if (!state.m_rhythm.Advance(deltaTime)) {
            continue;
        }
        RhythmRandom& random = state.m_rhythm.GetRandom();
        if (state.m_rhythm.IsBurstStart()) {
            // 鳴く時の 1 回目で、向き・距離・大きさを選び直す（同じ鳴く時の中は、同じ鳥が続けて鳴いて聞こえるように近くにする。B1）
            state.m_angle = 6.28318530718f * random.Next();
            state.m_distance = random.Range(kBirdNearDistance, kBirdFarDistance);
            state.m_volumeScale = random.Range(kCallVolumeMin, kCallVolumeMax);
        }
        const auto& clip = call.m_clips[static_cast<std::size_t>(random.Next() * static_cast<float>(call.m_clips.size())) % call.m_clips.size()];
        Engine::Vector3 spot = m_callSpots[static_cast<std::size_t>(NextRandom() * static_cast<float>(m_callSpots.size())) % m_callSpots.size()];
        if (listener != nullptr) {
            const float angle = state.m_angle + random.Range(-kBurstAngleJitter, kBurstAngleJitter);
            spot = listener->GetTransform().GetWorldPosition() + Engine::Vector3(std::sin(angle) * state.m_distance, kBirdHeight, std::cos(angle) * state.m_distance);
        }
        if (clip != nullptr) {
            callObject->GetTransform().SetLocalPosition(spot);
            callObject->GetComponent<Engine::AudioSource>().PlayOneShot(clip, call.m_volume * state.m_volumeScale);
        }
    }
}
