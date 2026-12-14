#include "Engine/Scene/Components/AudioListener.h"

#include "Engine/Platform/Audio/AudioSystem.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/Transform.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

namespace Engine {
    AudioListener::AudioListener() = default;

    AudioListener::~AudioListener() = default;

    void AudioListener::LateUpdate([[maybe_unused]] float deltaTime) {
        const Transform& transform = GetTransform();
        AudioListenerPose pose;
        pose.m_position = transform.GetWorldPosition();
        pose.m_forward = transform.Forward();
        pose.m_up = transform.Up();
        GetServices().GetAudioSystem().SetListener(pose);
    }

    // 欄は無い（名前から足せるように登録だけする。エンジン化の E1）
    ENGINE_REGISTER_COMPONENT(AudioListener, "Audio");
} // namespace Engine
