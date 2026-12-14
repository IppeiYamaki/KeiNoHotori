#include "Engine/Platform/Audio/AudioPlayback.h"

#include <cmath>
#include <format>
#include <utility>

#include <Windows.h>

#include <xaudio2.h>

#include "Engine/Platform/Audio/AudioSystem.h"
#include "Engine/Platform/Audio/SoundClip.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    AudioPlayback::~AudioPlayback() { Reset(); }

    AudioPlayback::AudioPlayback(AudioPlayback&& other) noexcept { MoveFrom(other); }

    AudioPlayback& AudioPlayback::operator=(AudioPlayback&& other) noexcept {
        if (this != &other) {
            Reset();
            MoveFrom(other);
        }
        return *this;
    }

    void AudioPlayback::MoveFrom(AudioPlayback& other) noexcept {
        m_system = std::exchange(other.m_system, nullptr);
        m_voice = std::exchange(other.m_voice, nullptr);
        m_clip = std::move(other.m_clip);
        other.m_clip.reset();
        m_bus = other.m_bus;
        m_defaultMatrix = other.m_defaultMatrix;
        m_emitter = other.m_emitter;
        m_volume = other.m_volume;
        m_pitch = other.m_pitch;
        m_isLooping = other.m_isLooping;
        m_isSpatial = other.m_isSpatial;
        m_isStarted = std::exchange(other.m_isStarted, false);
        m_isPaused = std::exchange(other.m_isPaused, false);
        m_isVoiceRunning = std::exchange(other.m_isVoiceRunning, false);
        m_restartOnResume = std::exchange(other.m_restartOnResume, false);
        m_pendingFade = std::exchange(other.m_pendingFade, PendingFade::None);
        m_fadeStart = other.m_fadeStart;
        // AudioSystem の一覧は、持ち手の場所を覚えているので付け替える（置き換えなので確保しない）
        if (m_system != nullptr) {
            m_system->ReplacePlayback(other, *this);
        }
    }

    bool AudioPlayback::Initialize(AudioSystem& system, std::shared_ptr<const SoundClip> clip, AudioBus bus) {
        Reset();
        m_bus = bus;
        if (clip == nullptr || !system.IsInitialized()) {
            return false;
        }
        const SoundFormat& format = clip->GetFormat();
        IXAudio2SourceVoice* voice = system.CreateSourceVoice(format, bus);
        if (voice == nullptr) {
            return false;
        }
        m_system = &system;
        m_voice = voice;
        m_clip = std::move(clip);
        m_system->ReadDefaultOutputMatrix(*m_voice, m_bus, format.m_channelCount, m_defaultMatrix);
        m_system->RegisterPlayback(*this);
        m_voice->SetVolume(m_volume);
        m_voice->SetFrequencyRatio(m_pitch);
        return true;
    }

    void AudioPlayback::Reset() {
        if (m_voice != nullptr) {
            // 鳴っている声は、音量を下げてから AudioSystem が後で壊す（すぐ壊すと波形が途中で切れて、ぷつっと鳴る）。
            // 鳴っていない声は、ここで壊す（DestroyVoice は音のスレッドが声を使い終わるまで待つので、この後に音のバイトを手放してよい）
            if (IsSounding()) {
                m_system->RetireVoice(*m_voice, std::move(m_clip));
            }
            else {
                m_voice->DestroyVoice();
            }
            m_voice = nullptr;
            m_system->UnregisterPlayback(*this);
        }
        m_system = nullptr;
        m_clip.reset();
        m_pendingFade = PendingFade::None;
        m_isStarted = false;
        m_isPaused = false;
        m_isVoiceRunning = false;
        m_restartOnResume = false;
    }

    void AudioPlayback::Play() {
        if (m_voice == nullptr || !m_system->CanPlay()) {
            return;
        }
        m_isStarted = true;
        m_isPaused = false;
        m_restartOnResume = false;
        // 鳴っている間（音量を下げている途中も）は、音量を 0 に下げてから、AudioSystem::Update で頭から鳴らし直す（ぷつっと鳴らないように）
        if (IsSounding()) {
            BeginFade(PendingFade::Restart);
            return;
        }
        StartFromHead();
    }

    void AudioPlayback::Stop() {
        if (m_voice == nullptr) {
            return;
        }
        m_isStarted = false;
        m_isPaused = false;
        m_restartOnResume = false;
        if (IsSounding()) {
            BeginFade(PendingFade::Stop);
            return;
        }
        m_pendingFade = PendingFade::None;
        m_voice->Stop(0);
        m_voice->FlushSourceBuffers();
        m_isVoiceRunning = false;
        m_voice->SetVolume(m_volume);
    }

    void AudioPlayback::Pause() {
        if (!IsPlaying()) {
            return;
        }
        // 頭から鳴らし直す途中なら、続きから鳴らすときに頭から鳴らす（今の声に残っているのは前の回の音）
        m_restartOnResume = m_pendingFade == PendingFade::Restart;
        m_isPaused = true;
        BeginFade(PendingFade::Pause);
    }

    void AudioPlayback::Resume() {
        if (m_voice == nullptr || !m_isPaused) {
            return;
        }
        m_isPaused = false;
        if (m_pendingFade == PendingFade::Pause) {
            // まだ止めていない（音量を下げている途中）。音量を戻すか、頭から鳴らし直す方へ切り替える
            if (m_restartOnResume) {
                m_restartOnResume = false;
                m_pendingFade = PendingFade::Restart;
                return;
            }
            m_pendingFade = PendingFade::None;
            m_voice->SetVolume(m_volume);
            return;
        }
        if (m_restartOnResume) {
            m_restartOnResume = false;
            StartFromHead();
            return;
        }
        // 音量 0 で止めてあるので、動かしてから音量を戻す（XAudio2 がなめらかに上げる）
        m_voice->Start(0);
        m_isVoiceRunning = true;
        m_voice->SetVolume(m_volume);
    }

    bool AudioPlayback::IsPlaying() const {
        // XAudio2 が止まった後は、積んだ入れ物が減らないので、鳴っていないとする
        if (m_voice == nullptr || !m_isStarted || m_isPaused || !m_system->CanPlay()) {
            return false;
        }
        if (m_pendingFade == PendingFade::Restart) {
            return true;
        }
        XAUDIO2_VOICE_STATE state = {};
        m_voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        return state.BuffersQueued > 0;
    }

    bool AudioPlayback::IsSounding() const {
        if (m_voice == nullptr || !m_isVoiceRunning || !m_system->CanPlay()) {
            return false;
        }
        XAUDIO2_VOICE_STATE state = {};
        m_voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        return state.BuffersQueued > 0;
    }

    void AudioPlayback::BeginFade(PendingFade action) {
        // 1 回で 0 にしても、XAudio2 が 1 回の処理（10 ms）の間になめらかに下げる（LT の plan18b/tools/xaudio2_fade_probe.cpp で測った）。
        // 下げ終わるのを待ってから、AudioSystem::Update が CompleteFade を呼ぶ
        if (m_pendingFade == PendingFade::None) {
            m_voice->SetVolume(0.0f);
            m_fadeStart = std::chrono::steady_clock::now();
        }
        m_pendingFade = action;
    }

    void AudioPlayback::CompleteFade() {
        const PendingFade action = std::exchange(m_pendingFade, PendingFade::None);
        switch (action) {
        case PendingFade::Stop:
            m_voice->Stop(0);
            m_voice->FlushSourceBuffers();
            m_isVoiceRunning = false;
            m_voice->SetVolume(m_volume);
            break;
        case PendingFade::Pause:
            // 音量は 0 のまま止める（Resume で戻す）
            m_voice->Stop(0);
            m_isVoiceRunning = false;
            break;
        case PendingFade::Restart:
            StartFromHead();
            break;
        case PendingFade::None:
            break;
        }
    }

    void AudioPlayback::StartFromHead() {
        // 止めて、積んである入れ物を捨ててから、音の全部を 1 つの入れ物で積み直す
        m_pendingFade = PendingFade::None;
        m_voice->Stop(0);
        m_voice->FlushSourceBuffers();
        m_isVoiceRunning = false;
        const std::span<const std::byte> samples = m_clip->GetSamples();
        XAUDIO2_BUFFER buffer = {};
        buffer.Flags = XAUDIO2_END_OF_STREAM;
        buffer.AudioBytes = static_cast<UINT32>(samples.size());
        buffer.pAudioData = reinterpret_cast<const BYTE*>(samples.data());
        buffer.LoopCount = m_isLooping ? XAUDIO2_LOOP_INFINITE : 0;
        const HRESULT result = m_voice->SubmitSourceBuffer(&buffer);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IXAudio2SourceVoice::SubmitSourceBuffer (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            m_isStarted = false;
            m_isPaused = false;
            m_voice->SetVolume(m_volume);
            return;
        }
        if (m_isSpatial) {
            ApplySpatial();
        }
        m_voice->Start(0);
        m_isVoiceRunning = true;
        // 音量を 0 に下げていた（鳴らし直し、一時停止）ときは、ここでなめらかに戻る
        m_voice->SetVolume(m_volume);
    }

    void AudioPlayback::SetLooping(bool isLooping) {
        // 鳴っている間に off にしたら、今の回の終わりでループを抜ける（on にしたのは次の Play から。積んだ入れ物のループの数は変えられない）
        if (m_isLooping && !isLooping && m_voice != nullptr && m_isStarted) {
            m_voice->ExitLoop();
        }
        m_isLooping = isLooping;
    }

    void AudioPlayback::SetVolume(float volume) {
        const bool isValid = std::isfinite(volume) && volume >= 0.0f && volume <= 1.0f;
        ENGINE_ASSERT(isValid, "Volume must be between 0 and 1.");
        if (!isValid) {
            return;
        }
        m_volume = volume;
        // 音量を 0 に下げている途中（止める、一時停止、鳴らし直し）と一時停止の間は、覚えるだけにする（終わったときに当てる）
        if (m_voice != nullptr && m_pendingFade == PendingFade::None && !m_isPaused) {
            m_voice->SetVolume(volume);
        }
    }

    void AudioPlayback::SetPitch(float pitch) {
        const bool isValid = std::isfinite(pitch) && pitch >= 0.25f && pitch <= 4.0f;
        ENGINE_ASSERT(isValid, "Pitch must be between 0.25 and 4.");
        if (!isValid) {
            return;
        }
        m_pitch = pitch;
        if (m_voice != nullptr) {
            m_voice->SetFrequencyRatio(pitch);
        }
    }

    void AudioPlayback::SetSpatial(bool isSpatial) {
        if (m_isSpatial == isSpatial) {
            return;
        }
        m_isSpatial = isSpatial;
        if (m_voice == nullptr) {
            return;
        }
        if (isSpatial) {
            ApplySpatial();
        }
        else {
            ApplyDefaultMatrix();
        }
    }

    void AudioPlayback::SetDistanceRange(float minDistance, float maxDistance) {
        const bool isValid = std::isfinite(minDistance) && std::isfinite(maxDistance) && minDistance > 0.0f && maxDistance > minDistance;
        ENGINE_ASSERT(isValid, "Distance range needs 0 < min distance < max distance.");
        if (!isValid) {
            return;
        }
        m_emitter.m_minDistance = minDistance;
        m_emitter.m_maxDistance = maxDistance;
    }

    void AudioPlayback::ApplySpatial() {
        if (m_voice == nullptr) {
            return;
        }
        const std::uint32_t channelCount = m_clip->GetFormat().m_channelCount;
        std::array<float, kMaxMatrixSize> matrix = {};
        if (!m_system->CalculateSpatialMatrix(m_emitter, channelCount, matrix)) {
            ApplyDefaultMatrix();
            return;
        }
        m_system->ApplyOutputMatrix(*m_voice, m_bus, channelCount, matrix);
    }

    void AudioPlayback::ApplyDefaultMatrix() {
        if (m_voice == nullptr) {
            return;
        }
        m_system->ApplyOutputMatrix(*m_voice, m_bus, m_clip->GetFormat().m_channelCount, m_defaultMatrix);
    }

    void AudioPlayback::DetachBySystem() {
        if (m_voice != nullptr) {
            m_voice->DestroyVoice();
            m_voice = nullptr;
        }
        m_system = nullptr;
        m_clip.reset();
        m_pendingFade = PendingFade::None;
        m_isStarted = false;
        m_isPaused = false;
        m_isVoiceRunning = false;
        m_restartOnResume = false;
    }
} // namespace Engine
