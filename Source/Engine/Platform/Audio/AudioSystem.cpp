#include "Engine/Platform/Audio/AudioSystem.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <format>
#include <utility>

#include <Windows.h>

#include <wrl/client.h>
#include <xaudio2.h>

#include "Engine/Platform/Audio/AudioPlayback.h"
#include "Engine/Platform/Audio/SoundClip.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

// XAudio2 と X3DAudio（Windows 10 から入っている XAudio2.9）。.vcxproj の AdditionalDependencies ではなく、使う .cpp に書く
// （LT のテストの exe も、.vcxproj を直さずにリンクできる。lanes18 の「重なる所」）
#pragma comment(lib, "xaudio2.lib")

namespace Engine {
    namespace {
        constexpr float kMaxFrequencyRatio = 4.0f; ///< 声の音の高さの上限（AudioPlayback::SetPitch と PlayOneShot の上限）
        constexpr std::size_t kMaxMatrixSize = 16; ///< 元のチャンネル 2 × 出力のチャンネル 8

        [[nodiscard]] bool IsValidVolume(float volume) { return std::isfinite(volume) && volume >= 0.0f && volume <= 1.0f; }

        [[nodiscard]] bool IsValidPitch(float pitch) { return std::isfinite(pitch) && pitch >= 0.25f && pitch <= kMaxFrequencyRatio; }

        /// @brief 声が鳴らす入れ物を積んでいるか。
        [[nodiscard]] bool HasQueuedBuffers(IXAudio2SourceVoice& voice) {
            XAUDIO2_VOICE_STATE state = {};
            voice.GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
            return state.BuffersQueued > 0;
        }
    } // namespace

    struct AudioSystem::Impl final : public IXAudio2EngineCallback {
        /// @brief PlayOneShot の声 1 つ。
        struct OneShotVoice {
            IXAudio2SourceVoice* m_voice = nullptr;
            SoundFormat m_format;
            AudioBus m_bus = AudioBus::Effects;
            std::shared_ptr<const SoundClip> m_clip; ///< 鳴っている間だけ持つ（鳴り終わったら Update で手放す）
            std::array<float, kMaxMatrixSize> m_defaultMatrix = {};
            std::uint64_t m_order = 0; ///< 鳴らし始めた順（一番古い声を探す）
        };

        // IXAudio2EngineCallback（音のスレッドから呼ばれる。印を立てるだけにする）
        void __stdcall OnProcessingPassStart() override {}
        void __stdcall OnProcessingPassEnd() override {}
        void __stdcall OnCriticalError(HRESULT error) override {
            m_criticalError.store(error);
            m_hasCriticalError.store(true);
        }

        Microsoft::WRL::ComPtr<IXAudio2> m_xaudio;
        IXAudio2MasteringVoice* m_masterVoice = nullptr;
        std::array<IXAudio2SubmixVoice*, kAudioBusCount> m_busVoices = {};
        std::uint32_t m_outputChannelCount = 0;
        SpatialAudioCalculator m_spatial;
        /// @brief 音量を下げてから壊す声。
        struct RetiringVoice {
            IXAudio2SourceVoice* m_voice = nullptr;
            std::shared_ptr<const SoundClip> m_clip; ///< 声を壊すまで持つ
            std::chrono::steady_clock::time_point m_since;
        };

        std::vector<OneShotVoice> m_oneShots;
        std::vector<RetiringVoice> m_retiringVoices;
        std::uint64_t m_oneShotOrder = 0;
        bool m_isCallbackRegistered = false;
        std::atomic<bool> m_hasCriticalError = false;
        std::atomic<HRESULT> m_criticalError = S_OK;
        bool m_hasReportedCriticalError = false;
    };

    AudioSystem::AudioSystem() { m_busVolumes.fill(1.0f); }

    AudioSystem::~AudioSystem() { Finalize(); }

    bool AudioSystem::Initialize() {
        if (m_impl != nullptr) {
            return true;
        }
        auto impl = std::make_unique<Impl>();
        HRESULT result = XAudio2Create(impl->m_xaudio.GetAddressOf(), 0, XAUDIO2_DEFAULT_PROCESSOR);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: XAudio2Create (hr=0x{:08X}). Sounds are not played.", static_cast<unsigned int>(result)));
            return false;
        }
        // ここから後の失敗は、作った物を逆の順に壊してから返す
        const auto release = [&impl] {
            for (IXAudio2SubmixVoice*& busVoice : impl->m_busVoices) {
                if (busVoice != nullptr) {
                    busVoice->DestroyVoice();
                    busVoice = nullptr;
                }
            }
            if (impl->m_masterVoice != nullptr) {
                impl->m_masterVoice->DestroyVoice();
                impl->m_masterVoice = nullptr;
            }
            if (impl->m_isCallbackRegistered) {
                impl->m_xaudio->UnregisterForCallbacks(impl.get());
            }
            impl->m_xaudio->StopEngine();
            impl->m_xaudio.Reset();
        };
        result = impl->m_xaudio->RegisterForCallbacks(impl.get());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IXAudio2::RegisterForCallbacks (hr=0x{:08X}). Sounds are not played.", static_cast<unsigned int>(result)));
            release();
            return false;
        }
        impl->m_isCallbackRegistered = true;

        // 既定の音の機器。無い PC（音の機器を外したサーバーなど）では、ここで失敗する
        result = impl->m_xaudio->CreateMasteringVoice(&impl->m_masterVoice);
        if (result == CO_E_NOTINITIALIZED) {
            ENGINE_LOG_ERROR("failed: IXAudio2::CreateMasteringVoice needs COM on this thread (initialize ComApartment before AudioSystem). Sounds are not played.");
            release();
            return false;
        }
        if (FAILED(result)) {
            ENGINE_LOG_WARN(std::format("No audio output device is available (IXAudio2::CreateMasteringVoice, hr=0x{:08X}). Sounds are not played.", static_cast<unsigned int>(result)));
            release();
            return false;
        }
        XAUDIO2_VOICE_DETAILS masterDetails = {};
        impl->m_masterVoice->GetVoiceDetails(&masterDetails);
        DWORD channelMask = 0;
        result = impl->m_masterVoice->GetChannelMask(&channelMask);
        if (FAILED(result)) {
            channelMask = 0;
        }
        impl->m_outputChannelCount = masterDetails.InputChannels;

        // バスは、主の声と同じチャンネルの数と周波数の submix の声（再生の声 → バスの声 → 主の声）
        for (std::size_t bus = 0; bus < kAudioBusCount; ++bus) {
            result = impl->m_xaudio->CreateSubmixVoice(&impl->m_busVoices[bus], masterDetails.InputChannels, masterDetails.InputSampleRate);
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: IXAudio2::CreateSubmixVoice for bus {} (hr=0x{:08X}). Sounds are not played.", bus, static_cast<unsigned int>(result)));
                release();
                return false;
            }
        }
        // 3D の計算は、出力のチャンネルの印のビットの数がチャンネルの数と合うときだけ準備する（合わないと X3DAudio の行列の並びが出力と食い違う）。
        // 印が取れないステレオは、ステレオの印とみなす。準備しなければ、3D の音を 3D にせずに鳴らす（失敗しても止めない）
        const auto maskChannelCount = static_cast<std::uint32_t>(std::popcount(static_cast<std::uint32_t>(channelMask)));
        if (maskChannelCount == masterDetails.InputChannels || (channelMask == 0 && masterDetails.InputChannels == 2)) {
            [[maybe_unused]] const bool isSpatialReady = impl->m_spatial.Initialize(static_cast<std::uint32_t>(channelMask), masterDetails.InputChannels);
        }
        else {
            ENGINE_LOG_WARN(std::format("The speaker mask 0x{:X} does not match {} output channels; 3D sounds are played without 3D.", static_cast<std::uint32_t>(channelMask),
                masterDetails.InputChannels));
        }

        m_impl = std::move(impl);
        m_impl->m_masterVoice->SetVolume(m_isMuted ? 0.0f : m_masterVolume); // 音を消していれば 0（8c-2c）
        for (std::size_t bus = 0; bus < kAudioBusCount; ++bus) {
            m_impl->m_busVoices[bus]->SetVolume(m_busVolumes[bus]);
        }
        ENGINE_LOG_INFO(std::format("XAudio2 is ready ({} output channels, {} Hz).", masterDetails.InputChannels, masterDetails.InputSampleRate));
        return true;
    }

    void AudioSystem::Finalize() {
        // 音を消す印は、初期化していなくても下ろす（8c-2c）
        m_isMuted = false;
        if (m_impl == nullptr) {
            return;
        }
        // 声は、流れる先（バスの声、主の声）より先に壊す（終わるときは、音量を下げるのを待たない）
        for (Impl::OneShotVoice& oneShot : m_impl->m_oneShots) {
            oneShot.m_voice->DestroyVoice();
        }
        m_impl->m_oneShots.clear();
        for (Impl::RetiringVoice& retiring : m_impl->m_retiringVoices) {
            retiring.m_voice->DestroyVoice();
        }
        m_impl->m_retiringVoices.clear();
        if (!m_playbacks.empty()) {
            ENGINE_LOG_WARN(std::format("{} audio playbacks still exist at AudioSystem::Finalize; their voices are destroyed here (release AudioPlayback before the audio system ends).",
                m_playbacks.size()));
            const std::vector<AudioPlayback*> playbacks = std::move(m_playbacks);
            m_playbacks.clear();
            for (AudioPlayback* playback : playbacks) {
                playback->DetachBySystem();
            }
        }
        for (IXAudio2SubmixVoice*& busVoice : m_impl->m_busVoices) {
            busVoice->DestroyVoice();
            busVoice = nullptr;
        }
        m_impl->m_masterVoice->DestroyVoice();
        m_impl->m_masterVoice = nullptr;
        m_impl->m_xaudio->UnregisterForCallbacks(m_impl.get());
        m_impl->m_xaudio->StopEngine();
        m_impl->m_xaudio.Reset();
        m_impl.reset();
        m_listenerCountThisFrame = 0;
        m_hasListener = false;
        m_isPaused = false;
    }

    bool AudioSystem::IsInitialized() const { return m_impl != nullptr; }

    void AudioSystem::Update() {
        // 聞き手は、このフレームの LateUpdate で AudioListener が置いた物を使う
        m_hasListener = m_listenerCountThisFrame > 0;
        if (m_listenerCountThisFrame > 1 && !m_hasWarnedManyListeners) {
            ENGINE_LOG_WARN(std::format("{} AudioListeners set the listener in one frame; the last one is used (keep one AudioListener in a scene).", m_listenerCountThisFrame));
            m_hasWarnedManyListeners = true;
        }
        m_listenerCountThisFrame = 0;
        if (m_impl == nullptr) {
            return;
        }
        if (m_impl->m_hasCriticalError.load() && !m_impl->m_hasReportedCriticalError) {
            ENGINE_LOG_ERROR(std::format("failed: XAudio2 stopped with a critical error (hr=0x{:08X}), for example because the audio device was removed. Sounds are not played until the application restarts.",
                static_cast<unsigned int>(m_impl->m_criticalError.load())));
            m_impl->m_hasReportedCriticalError = true;
        }

        // 音量を下げ終わった声の、止める・一時停止・鳴らし直しと、壊すこと
        const auto now = std::chrono::steady_clock::now();
        for (AudioPlayback* playback : m_playbacks) {
            if (playback->m_pendingFade != AudioPlayback::PendingFade::None && now - playback->m_fadeStart >= kFadeTime) {
                playback->CompleteFade();
            }
        }
        std::erase_if(m_impl->m_retiringVoices, [now](Impl::RetiringVoice& retiring) {
            if (now - retiring.m_since < kFadeTime) {
                return false;
            }
            retiring.m_voice->DestroyVoice();
            return true;
        });

        // 鳴り終わった使い切りの声は、音を手放して溜めに戻す
        for (Impl::OneShotVoice& oneShot : m_impl->m_oneShots) {
            if (oneShot.m_clip != nullptr && !HasQueuedBuffers(*oneShot.m_voice)) {
                oneShot.m_clip.reset();
            }
        }

        // 止めている間（Debug の停止と一時停止。8c-2b）は声が鳴らず、LateUpdate も動かないので聞き手が置かれない。3D を当てず、聞き手の確かめもしない
        // （続きから鳴らすフレームは、その前の LateUpdate で聞き手が置かれてから当てる）
        if (m_isPaused) {
            return;
        }
        bool hasSpatialPlayback = false;
        for (AudioPlayback* playback : m_playbacks) {
            if (playback->IsSpatial()) {
                hasSpatialPlayback = true;
                playback->ApplySpatial();
            }
        }
        if (hasSpatialPlayback && !m_hasListener && !m_hasWarnedNoListener) {
            ENGINE_LOG_WARN("A 3D sound exists, but no AudioListener set the listener in this frame; 3D sounds are played without 3D (add an AudioListener to the main camera).");
            m_hasWarnedNoListener = true;
        }
    }

    void AudioSystem::SetMasterVolume(float volume) {
        const bool isValid = IsValidVolume(volume);
        ENGINE_ASSERT(isValid, "Master volume must be between 0 and 1.");
        if (!isValid) {
            return;
        }
        m_masterVolume = volume;
        // 音を消している間は値を覚えるだけ（主の声は 0 のまま。消すのを止めたときに置く。8c-2c）
        if (m_impl != nullptr && !m_isMuted) {
            m_impl->m_masterVoice->SetVolume(volume);
        }
    }

    void AudioSystem::SetMuted(bool isMuted) {
        m_isMuted = isMuted;
        // 主の声には、消している間は 0、消すのを止めたら覚えている主の音量を置く（初期化していなければ、Initialize が置く）
        if (m_impl != nullptr) {
            m_impl->m_masterVoice->SetVolume(m_isMuted ? 0.0f : m_masterVolume);
        }
    }

    void AudioSystem::SetPaused(bool isPaused) {
        if (m_impl == nullptr || isPaused == m_isPaused) {
            return;
        }
        m_isPaused = isPaused;
        if (isPaused) {
            m_impl->m_xaudio->StopEngine();
            return;
        }
        const HRESULT result = m_impl->m_xaudio->StartEngine();
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IXAudio2::StartEngine (hr=0x{:08X}). Sounds are not played.", static_cast<unsigned int>(result)));
        }
    }

    void AudioSystem::SetBusVolume(AudioBus bus, float volume) {
        const bool isValid = IsValidVolume(volume);
        ENGINE_ASSERT(isValid, "Bus volume must be between 0 and 1.");
        if (!isValid) {
            return;
        }
        const auto index = static_cast<std::size_t>(bus);
        m_busVolumes[index] = volume;
        if (m_impl != nullptr) {
            m_impl->m_busVoices[index]->SetVolume(volume);
        }
    }

    void AudioSystem::PlayOneShot(const std::shared_ptr<const SoundClip>& clip, AudioBus bus, float volume, float pitch, const AudioEmitterSettings* emitter) {
        const bool isValid = IsValidVolume(volume) && IsValidPitch(pitch);
        ENGINE_ASSERT(isValid, "PlayOneShot needs a volume between 0 and 1 and a pitch between 0.25 and 4.");
        if (!isValid || !CanPlay() || clip == nullptr) {
            return;
        }
        const SoundFormat& format = clip->GetFormat();
        std::vector<Impl::OneShotVoice>& oneShots = m_impl->m_oneShots;

        // 鳴り終わった、同じ形式と同じバスの声を使い回す。無ければ作り、溜めがいっぱいなら一番古い声を壊して作り直す
        Impl::OneShotVoice* target = nullptr;
        for (Impl::OneShotVoice& oneShot : oneShots) {
            if (oneShot.m_format == format && oneShot.m_bus == bus && !HasQueuedBuffers(*oneShot.m_voice)) {
                target = &oneShot;
                break;
            }
        }
        if (target == nullptr) {
            if (oneShots.size() >= kMaxOneShotVoices) {
                // 鳴り終わった声（形式かバスが違う物）があれば、そのうち一番古い物を壊す。全部が鳴っているときだけ、鳴っている一番古い物を止める
                const auto isOlder = [](const Impl::OneShotVoice& a, const Impl::OneShotVoice& b) {
                    const bool isAIdle = !HasQueuedBuffers(*a.m_voice);
                    const bool isBIdle = !HasQueuedBuffers(*b.m_voice);
                    return isAIdle != isBIdle ? isAIdle : a.m_order < b.m_order;
                };
                const auto oldest = std::min_element(oneShots.begin(), oneShots.end(), isOlder);
                // 鳴っている声は、音量を下げてから壊す（ぷつっと鳴らないように）
                if (HasQueuedBuffers(*oldest->m_voice)) {
                    RetireVoice(*oldest->m_voice, std::move(oldest->m_clip));
                }
                else {
                    oldest->m_voice->DestroyVoice();
                }
                oneShots.erase(oldest);
            }
            IXAudio2SourceVoice* voice = CreateSourceVoice(format, bus);
            if (voice == nullptr) {
                return;
            }
            Impl::OneShotVoice created;
            created.m_voice = voice;
            created.m_format = format;
            created.m_bus = bus;
            ReadDefaultOutputMatrix(*voice, bus, format.m_channelCount, created.m_defaultMatrix);
            oneShots.push_back(std::move(created));
            target = &oneShots.back();
        }

        IXAudio2SourceVoice& voice = *target->m_voice;
        std::array<float, kMaxMatrixSize> matrix = {};
        if (emitter == nullptr || !CalculateSpatialMatrix(*emitter, format.m_channelCount, matrix)) {
            matrix = target->m_defaultMatrix;
        }
        ApplyOutputMatrix(voice, bus, format.m_channelCount, matrix);
        voice.SetVolume(volume);
        voice.SetFrequencyRatio(pitch);
        const std::span<const std::byte> samples = clip->GetSamples();
        XAUDIO2_BUFFER buffer = {};
        buffer.Flags = XAUDIO2_END_OF_STREAM;
        buffer.AudioBytes = static_cast<UINT32>(samples.size());
        buffer.pAudioData = reinterpret_cast<const BYTE*>(samples.data());
        const HRESULT result = voice.SubmitSourceBuffer(&buffer);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IXAudio2SourceVoice::SubmitSourceBuffer for a one-shot sound (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return;
        }
        voice.Start(0);
        target->m_clip = clip;
        target->m_order = ++m_impl->m_oneShotOrder;
    }

    void AudioSystem::StopAllOneShots() {
        if (m_impl == nullptr) {
            return;
        }
        // 鳴っている声は、音量を下げてから壊す（ぷつっと鳴らないように。音の全体を止めている間も Update は毎フレーム呼ばれるので、kFadeTime の後に壊れる）
        std::erase_if(m_impl->m_oneShots, [this](Impl::OneShotVoice& oneShot) {
            if (!HasQueuedBuffers(*oneShot.m_voice)) {
                return false;
            }
            RetireVoice(*oneShot.m_voice, std::move(oneShot.m_clip));
            return true;
        });
    }

    void AudioSystem::SetListener(const AudioListenerPose& pose) {
        m_listener = pose;
        ++m_listenerCountThisFrame;
    }

    std::size_t AudioSystem::GetActiveOneShotCount() const {
        if (!CanPlay()) {
            return 0;
        }
        return static_cast<std::size_t>(std::count_if(m_impl->m_oneShots.begin(), m_impl->m_oneShots.end(), [](const Impl::OneShotVoice& oneShot) { return HasQueuedBuffers(*oneShot.m_voice); }));
    }

    IXAudio2SourceVoice* AudioSystem::CreateSourceVoice(const SoundFormat& format, AudioBus bus) {
        if (m_impl == nullptr) {
            return nullptr;
        }
        WAVEFORMATEX waveFormat = {};
        waveFormat.wFormatTag = format.m_isFloat ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_PCM;
        waveFormat.nChannels = format.m_channelCount;
        waveFormat.nSamplesPerSec = format.m_sampleRate;
        waveFormat.nBlockAlign = static_cast<WORD>(format.GetBlockAlign());
        waveFormat.nAvgBytesPerSec = format.m_sampleRate * format.GetBlockAlign();
        waveFormat.wBitsPerSample = format.m_bitsPerSample;
        waveFormat.cbSize = 0;
        XAUDIO2_SEND_DESCRIPTOR send = { 0, m_impl->m_busVoices[static_cast<std::size_t>(bus)] };
        const XAUDIO2_VOICE_SENDS sends = { 1, &send };
        IXAudio2SourceVoice* voice = nullptr;
        const HRESULT result = m_impl->m_xaudio->CreateSourceVoice(&voice, &waveFormat, 0, kMaxFrequencyRatio, nullptr, &sends, nullptr);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IXAudio2::CreateSourceVoice ({} channels, {} Hz, {} bits{}) (hr=0x{:08X}).", format.m_channelCount, format.m_sampleRate,
                format.m_bitsPerSample, format.m_isFloat ? " float" : "", static_cast<unsigned int>(result)));
            return nullptr;
        }
        return voice;
    }

    void AudioSystem::ReadDefaultOutputMatrix(IXAudio2SourceVoice& voice, AudioBus bus, std::uint32_t sourceChannelCount, std::span<float> matrix) const {
        std::fill(matrix.begin(), matrix.end(), 0.0f);
        if (m_impl == nullptr || matrix.size() < static_cast<std::size_t>(sourceChannelCount) * m_impl->m_outputChannelCount) {
            return;
        }
        voice.GetOutputMatrix(m_impl->m_busVoices[static_cast<std::size_t>(bus)], sourceChannelCount, m_impl->m_outputChannelCount, matrix.data());
    }

    void AudioSystem::ApplyOutputMatrix(IXAudio2SourceVoice& voice, AudioBus bus, std::uint32_t sourceChannelCount, std::span<const float> matrix) const {
        if (m_impl == nullptr || matrix.size() < static_cast<std::size_t>(sourceChannelCount) * m_impl->m_outputChannelCount) {
            return;
        }
        voice.SetOutputMatrix(m_impl->m_busVoices[static_cast<std::size_t>(bus)], sourceChannelCount, m_impl->m_outputChannelCount, matrix.data());
    }

    bool AudioSystem::CalculateSpatialMatrix(const AudioEmitterSettings& emitter, std::uint32_t sourceChannelCount, std::span<float> matrix) const {
        if (m_impl == nullptr || !m_hasListener) {
            return false;
        }
        return m_impl->m_spatial.Calculate(m_listener, emitter, sourceChannelCount, matrix);
    }

    std::size_t AudioSystem::GetRetiringVoiceCount() const { return m_impl != nullptr ? m_impl->m_retiringVoices.size() : 0u; }

    void AudioSystem::RetireVoice(IXAudio2SourceVoice& voice, std::shared_ptr<const SoundClip> clip) {
        voice.SetVolume(0.0f);
        m_impl->m_retiringVoices.push_back({ &voice, std::move(clip), std::chrono::steady_clock::now() });
    }

    void AudioSystem::RegisterPlayback(AudioPlayback& playback) { m_playbacks.push_back(&playback); }

    void AudioSystem::UnregisterPlayback(const AudioPlayback& playback) { std::erase(m_playbacks, &playback); }

    void AudioSystem::ReplacePlayback(const AudioPlayback& from, AudioPlayback& to) noexcept {
        std::replace(m_playbacks.begin(), m_playbacks.end(), const_cast<AudioPlayback*>(&from), &to);
    }

    bool AudioSystem::CanPlay() const { return m_impl != nullptr && !m_impl->m_hasCriticalError.load(); }
} // namespace Engine
