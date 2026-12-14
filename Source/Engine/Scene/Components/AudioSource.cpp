#include "Engine/Scene/Components/AudioSource.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "Engine/Platform/Audio/AudioSystem.h"
#include "Engine/Platform/Audio/SoundClip.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

#if ENGINE_DEBUG_TOOLS
#include <format>
#include <string>

#include "Engine/Scene/DebugCode.h"
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace {
    /// @brief インスペクターの欄の範囲と速さ。距離は 0 < 近い < 遠い でないとセッターがアサートで止まるので、欄の範囲と書き込みのラムダで守る
    ///        （近い距離と遠い距離の差は kDistanceGap 以上に保つ）。
    constexpr float kVolumeDragSpeed = 0.01f;
    constexpr float kPitchDragSpeed = 0.01f;
    constexpr float kMinPitch = 0.25f;
    constexpr float kMaxPitch = 4.0f;
    constexpr float kDistanceDragSpeed = 0.05f;
    constexpr float kMinDistanceLimit = 0.01f;
    constexpr float kMaxDistanceLimit = 1000.0f;
    constexpr float kDistanceGap = 0.01f;

    /// @brief 近い距離 minDistance に合う遠い距離（今の遠い距離か、近い距離より kDistanceGap 遠い所）。大きな値で差が float に丸められて消えても、minDistance より大きくする。
    [[nodiscard]] float GetMaxDistanceForMin(float maxDistance, float minDistance) {
        return std::max(maxDistance, std::max(minDistance + kDistanceGap, std::nextafter(minDistance, std::numeric_limits<float>::max())));
    }

    /// @brief 遠い距離 maxDistance に合う近い距離（今の近い距離か、遠い距離より kDistanceGap 近い所）。大きな値で差が float に丸められて消えても、maxDistance より小さくする。
    [[nodiscard]] float GetMinDistanceForMax(float minDistance, float maxDistance) {
        return std::min(minDistance, std::min(maxDistance - kDistanceGap, std::nextafter(maxDistance, 0.0f)));
    }
} // namespace

namespace Engine {
    AudioSource::AudioSource() = default;

    AudioSource::~AudioSource() = default;

    void AudioSource::SetClip(std::shared_ptr<const SoundClip> clip) {
        m_clip = std::move(clip);
        RebuildPlayback();
    }

    void AudioSource::SetBus(AudioBus bus) {
        if (m_bus == bus) {
            return;
        }
        m_bus = bus;
        RebuildPlayback();
    }

    void AudioSource::SetSpatial(bool isSpatial) {
        if (isSpatial) {
            UpdateEmitterPosition();
        }
        m_playback.SetSpatial(isSpatial);
    }

    void AudioSource::Play() {
        // 止まっている AudioSource は鳴らさない（LateUpdate が来ないので、3D の位置も古いままになる）
        if (!IsActiveAndEnabled()) {
            return;
        }
        if (m_playback.IsSpatial()) {
            UpdateEmitterPosition();
        }
        m_playback.Play();
    }

    void AudioSource::PlayOneShot(const std::shared_ptr<const SoundClip>& clip, float volumeScale) {
        const bool isValid = std::isfinite(volumeScale) && volumeScale >= 0.0f && volumeScale <= 1.0f;
        ENGINE_ASSERT(isValid, "Volume scale must be between 0 and 1.");
        if (!isValid || !IsActiveAndEnabled()) {
            return;
        }
        AudioEmitterSettings emitter = m_playback.GetEmitter();
        emitter.m_position = GetTransform().GetWorldPosition();
        GetServices().GetAudioSystem().PlayOneShot(clip, m_bus, m_playback.GetVolume() * volumeScale, m_playback.GetPitch(), m_playback.IsSpatial() ? &emitter : nullptr);
    }

    void AudioSource::OnStart() {
        m_hasStarted = true;
        if (m_isPlayOnStart) {
            Play();
        }
    }

    void AudioSource::OnEnable() {
        // OnStart の前に動き始めたとき（止めて付けた物を OnStart の前に有効にした）は、OnStart で鳴らすので、ここでは鳴らさない（2 回鳴らさない）
        if (m_isPlayOnStart && m_hasStarted) {
            Play();
        }
    }

    void AudioSource::OnDisable() { m_playback.Stop(); }

    void AudioSource::LateUpdate([[maybe_unused]] float deltaTime) {
        if (m_playback.IsSpatial()) {
            UpdateEmitterPosition();
        }
    }

    void AudioSource::OnDestroy() { m_playback.Reset(); }

    void AudioSource::RebuildPlayback() {
        // 声は音の形式とバスで決まるので、作り直す（音量、高さ、ループ、3D の設定は AudioPlayback が覚えている。
        // 音が無いか、音の機器が無ければ、声の無いまま（鳴らす口が何もしない））。鳴っていたら、作り直した声で頭から鳴らし直す
        const bool wasPlaying = m_playback.IsPlaying();
        m_playback.Initialize(GetServices().GetAudioSystem(), m_clip, m_bus);
        if (m_playback.IsSpatial()) {
            UpdateEmitterPosition();
        }
        if (wasPlaying) {
            Play();
        }
    }

    void AudioSource::UpdateEmitterPosition() { m_playback.SetEmitterPosition(GetTransform().GetWorldPosition()); }

    void AudioSource::Describe(TypeBuilder<AudioSource>& t) {
        // 音（資産の欄。Scene のファイルには Assets からの相対パスで書く。エンジン化の E2 ②）。鳴らす欄より先に入れる
        ENGINE_PROPERTY(t, "clip", GetClip, SetClip).Label("音", "Clip");
        // 再生中は押したときの動き（on で Play、off で Stop）なので保存しない（コードとしてコピーにも出さない）
        t.Property("playing", &AudioSource::IsPlaying,
             [](AudioSource& source, bool isPlaying) {
                 if (isPlaying) {
                     source.Play();
                 }
                 else {
                     source.Stop();
                 }
             })
            .Label("再生中", "Playing")
            .NotSaved();
        ENGINE_PROPERTY(t, "volume", GetVolume, SetVolume).Label("音量", "Volume").Speed(kVolumeDragSpeed).Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "pitch", GetPitch, SetPitch).Label("高さ", "Pitch").Speed(kPitchDragSpeed).Range(kMinPitch, kMaxPitch);
        ENGINE_PROPERTY(t, "looping", IsLooping, SetLooping).Label("ループ", "Loop");
        ENGINE_PROPERTY(t, "playOnStart", IsPlayOnStart, SetPlayOnStart).Label("OnStart で鳴らす", "Play on start");
        static_assert(kAudioBusCount == 2, "The bus choices must name every AudioBus.");
        ENGINE_PROPERTY(t, "bus", GetBus, SetBus)
            .Label("バス", "Bus")
            .Enum({ EnumItem(AudioBus::Music, "Music", "Music", "Music"), EnumItem(AudioBus::Effects, "Effects", "Effects", "Effects") });
        ENGINE_PROPERTY(t, "spatial", IsSpatial, SetSpatial).Label("3D", "Spatial");
        // 近い距離と遠い距離は 2 つ組のセッター（SetDistanceRange）。片方を入れるときは、相手を押して 0 < 近い < 遠い に保つ（ファイルから近い距離を先に読んでも、
        // 途中でセッターのアサートに当たらない）
        t.Property("minDistance", &AudioSource::GetMinDistance, [](AudioSource& source, float minDistance) { source.SetDistanceRange(minDistance, GetMaxDistanceForMin(source.GetMaxDistance(), minDistance)); })
            .Label("近い距離", "Min distance")
            .Speed(kDistanceDragSpeed)
            .DragRange(kMinDistanceLimit, kMaxDistanceLimit - kDistanceGap).MinExclusive(0.0)
            .Code("SetDistanceRange({minDistance}, {maxDistance})");
        t.Property("maxDistance", &AudioSource::GetMaxDistance, [](AudioSource& source, float maxDistance) { source.SetDistanceRange(GetMinDistanceForMax(source.GetMinDistance(), maxDistance), maxDistance); })
            .Label("遠い距離", "Max distance")
            .Speed(kDistanceDragSpeed)
            .DragRange(kMinDistanceLimit + kDistanceGap, kMaxDistanceLimit).MinExclusive(kDistanceGap)
            .Code("SetDistanceRange({minDistance}, {maxDistance})");
    }

#if ENGINE_DEBUG_TOOLS
    void AudioSource::OnDebugGui(IDebugGui& gui) {
        // 値の欄は欄の表（Describe）が出す。ここは音（資産）の名前と長さの文だけ
        const DebugLanguage language = gui.GetLanguage();
        if (m_clip == nullptr) {
            gui.ShowText(SelectDebugText(language, "音: 無し", "Clip: none"));
        }
        else {
            const SoundFormat& format = m_clip->GetFormat();
            const bool isJapanese = language == DebugLanguage::Japanese;
            const std::string clipText = isJapanese
                ? std::format("音: {}（{:.2f} 秒、{} Hz、{}）", m_clip->GetName(), m_clip->GetDuration(), format.m_sampleRate, format.m_channelCount == 1 ? "モノラル" : "ステレオ")
                : std::format("Clip: {} ({:.2f} s, {} Hz, {})", m_clip->GetName(), m_clip->GetDuration(), format.m_sampleRate, format.m_channelCount == 1 ? "mono" : "stereo");
            gui.ShowText(clipText.c_str());
        }
    }

#endif

    ENGINE_REGISTER_COMPONENT(AudioSource, "Audio");
} // namespace Engine
