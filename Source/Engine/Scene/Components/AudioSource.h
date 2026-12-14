#pragma once

#include <memory>

#include "Engine/Platform/Audio/AudioBus.h"
#include "Engine/Platform/Audio/AudioPlayback.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"

namespace Engine {
    class SoundClip;

    /// @brief 音を鳴らす Component。中に AudioPlayback（XAudio2 の声 1 つ）を持つ。
    /// @note  音は AssetManager::LoadSound で読んで SetClip で付ける。SetClip と SetBus は OnAwake の後（AddComponent の後）に呼ぶ。
    ///        PlayOnStart なら OnStart で鳴らす。無効にする（SetEnabled(false)、GameObject::SetActive(false)）と止め、有効に戻すと、PlayOnStart なら
    ///        頭から鳴らし直す。無効の間は Play と PlayOneShot が何もしない。破棄（Scene を下ろすときも）で止めて声を壊す。
    ///        3D にすると、LateUpdate で自分の Transform のワールドの位置を出どころにし、AudioSystem::Update が AudioListener からの左右と減りを当てる。
    ///        音量（0〜1）は、バスの音量と主の音量を掛けた後の倍率。時間の倍率（Time::SetTimeScale）では止まらない（止めるなら Pause）。
    ///        音の機器が無いときは、鳴らす口が何もしない（ほかの値はそのまま覚える）。
    class AudioSource final : public Component {
    public:
        AudioSource();
        ~AudioSource() override;

        /// @brief 欄の表（再生中（押したときの動きなので保存しない）、音量、高さ、ループ、OnStart で鳴らす、バス、3D、近い距離、遠い距離。インスペクター、
        ///        コードとしてコピー、保存に使う。音（資産）は表に無い。エンジン化の E1）。
        static void Describe(TypeBuilder<AudioSource>& t);

        /// @brief 鳴らす音（nullptr で外す）。鳴っていれば、新しい音を頭から鳴らす。PlayOnStart でも、OnStart の後に付けた音は Play を呼ぶまで鳴らない。
        void SetClip(std::shared_ptr<const SoundClip> clip);
        [[nodiscard]] const std::shared_ptr<const SoundClip>& GetClip() const { return m_clip; }

        /// @brief 流すバス（既定は Effects）。変えると声を作り直す（鳴っていれば、作り直した声で頭から鳴らし直す）。
        void SetBus(AudioBus bus);
        [[nodiscard]] AudioBus GetBus() const { return m_bus; }

        /// @brief 音量（0〜1。既定 1。範囲の外か有限でない値はアサートで止め、変えない）。
        void SetVolume(float volume) { m_playback.SetVolume(volume); }
        [[nodiscard]] float GetVolume() const { return m_playback.GetVolume(); }

        /// @brief 音の高さ（周波数の比。0.25〜4。既定 1。範囲の外か有限でない値はアサートで止め、変えない）。
        void SetPitch(float pitch) { m_playback.SetPitch(pitch); }
        [[nodiscard]] float GetPitch() const { return m_playback.GetPitch(); }

        /// @brief ループするか（既定は off）。on にしたのは次の Play から効く。鳴っている間に off にすると、今の回の終わりで止まる。
        void SetLooping(bool isLooping) { m_playback.SetLooping(isLooping); }
        [[nodiscard]] bool IsLooping() const { return m_playback.IsLooping(); }

        /// @brief OnStart で鳴らすか（既定は off）。有効に戻したときも、頭から鳴らす。
        void SetPlayOnStart(bool isPlayOnStart) { m_isPlayOnStart = isPlayOnStart; }
        [[nodiscard]] bool IsPlayOnStart() const { return m_isPlayOnStart; }

        /// @brief 3D にするか（既定は off）。3D の音はモノラルにすると、左右がはっきり分かる。
        void SetSpatial(bool isSpatial);
        [[nodiscard]] bool IsSpatial() const { return m_playback.IsSpatial(); }

        /// @brief 3D の距離（m）。近い距離までは減らず、そこから 近い距離 ÷ 距離 で減り、遠い距離で 0 になる（既定 1 と 50）。
        ///        0 < 近い距離 < 遠い距離 でなければアサートで止め、変えない。
        void SetDistanceRange(float minDistance, float maxDistance) { m_playback.SetDistanceRange(minDistance, maxDistance); }
        [[nodiscard]] float GetMinDistance() const { return m_playback.GetEmitter().m_minDistance; }
        [[nodiscard]] float GetMaxDistance() const { return m_playback.GetEmitter().m_maxDistance; }

        /// @brief 頭から鳴らす（鳴っていれば頭に戻す）。音が無いか、音の機器が無ければ何もしない。
        void Play();

        /// @brief 止める（次の Play は頭から）。
        void Stop() { m_playback.Stop(); }

        /// @brief 今の位置で止める（Resume で続きから）。
        void Pause() { m_playback.Pause(); }
        void Resume() { m_playback.Resume(); }

        /// @brief 鳴っているか（一時停止の間と、鳴り終わった後は false）。
        [[nodiscard]] bool IsPlaying() const { return m_playback.IsPlaying(); }
        [[nodiscard]] bool IsPaused() const { return m_playback.IsPaused(); }

        /// @brief 別の音を、使い切りの声で重ねて鳴らす（足音や当たりの音など。このバスと高さと、3D なら今の位置を使う。止める口は無い）。
        /// @param volumeScale この AudioSource の音量に掛ける倍率（0〜1）
        void PlayOneShot(const std::shared_ptr<const SoundClip>& clip, float volumeScale = 1.0f);

    protected:
        void OnStart() override;
        void OnEnable() override;
        void OnDisable() override;
        void LateUpdate(float deltaTime) override;
        void OnDestroy() override;

    private:
#if ENGINE_DEBUG_TOOLS
        /// @brief 音の名前と長さを出す（値の欄は欄の表 Describe が出す。エンジン化の E1）。
        void OnDebugGui(IDebugGui& gui) override;
#endif

        /// @brief 今の音とバスで声を作り直す（音が無いか、音の機器が無ければ声の無いまま）。
        void RebuildPlayback();

        /// @brief 3D の出どころを、自分の Transform のワールドの位置にする。
        void UpdateEmitterPosition();

        std::shared_ptr<const SoundClip> m_clip;
        AudioBus m_bus = AudioBus::Effects;
        AudioPlayback m_playback; ///< 声と、音量、高さ、ループ、3D の設定（声を作り直しても設定は残る）
        bool m_isPlayOnStart = false;
        bool m_hasStarted = false; ///< OnStart が済んだか（OnStart の前の OnEnable では鳴らさない）
    };
} // namespace Engine
