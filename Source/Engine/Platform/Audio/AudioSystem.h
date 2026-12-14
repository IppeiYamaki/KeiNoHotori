#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "Engine/Platform/Audio/AudioBus.h"
#include "Engine/Platform/Audio/SpatialAudio.h"

struct IXAudio2SourceVoice;

namespace Engine {
    class AudioPlayback;
    class SoundClip;
    struct SoundFormat;

    /// @brief 音の土台（XAudio2）。主の声、バスの声（BGM と効果音）、3D の音の計算、使い切りの効果音の声の溜めを持つ。
    /// @note  Application が 1 つ持ち（ModelPhysicsRuntime の後、DebugDraw の前に作り、World と game.OnFinalize の後に壊す）、
    ///        EngineServices で Scene に貸す（AudioSource が使う。FW12-ARC-005）。Scene の外（GameMain、Game のサービス）は Application::GetAudioSystem で取る。
    ///        音の機器が無いなどで Initialize に失敗しても、Application は止めない。そのときは全部の口が何もしない（音量の値だけは覚える）。
    ///        音量は 0〜1 の倍率（デシベルではない）。時間の倍率（Time::SetTimeScale）では、音は止まらず、遅くならない。
    ///        XAudio2 は音のスレッドで動くが、このクラスの口はメインのスレッドからだけ呼ぶ（コールバックで状態を変えない。再生の終わりは声の状態を見る）。
    ///        XAudio2 を include するのは .cpp だけ（pimpl）。
    class AudioSystem final {
    public:
        /// @brief PlayOneShot で同時に鳴らせる声の数（超えたら、一番古い声を止めて使う）。
        static constexpr std::size_t kMaxOneShotVoices = 32;

        /// @brief 鳴っている声を止める・壊す前に、音量を 0 に下げて待つ時間（XAudio2 は 1 回の処理（10 ms）の間に音量をなめらかに変える。その 3 回分）。
        static constexpr std::chrono::milliseconds kFadeTime{ 30 };

        AudioSystem();
        ~AudioSystem(); ///< Finalize を呼ぶ
        AudioSystem(const AudioSystem&) = delete;
        AudioSystem& operator=(const AudioSystem&) = delete;

        /// @brief XAudio2 の音の機器を開き、主の声とバスの声を作る（初期化済みなら何もせずに true）。
        /// @return 成功したら true。音の機器が無ければ Warn、ほかの失敗は Error を出して false（どちらも Application は止めない）
        /// @note  COM（ComApartment）を初期化したスレッドで呼ぶ。
        [[nodiscard]] bool Initialize();

        /// @brief 声を全部壊し、XAudio2 を外す。何度呼んでもよい。
        /// @note  まだ残っている AudioPlayback があれば、数を Warn に出し、その声もここで壊す（その AudioPlayback は、後で壊しても何もしない）。
        void Finalize();

        /// @brief Initialize が成功し、まだ Finalize していないか（失敗していれば、音は鳴らない。XAudio2 が途中で止まっても true のまま）。
        [[nodiscard]] bool IsInitialized() const;

        /// @brief 毎フレーム 1 回（Application が World::Update の後に）呼ぶ。3D の再生に聞き手からの左右と減りを当て、鳴り終わった使い切りの声を溜めに戻す。
        /// @note  このフレームに AudioListener が聞き手を置かなければ、3D の再生を 3D にせずに鳴らす（初めて 1 回 Warn）。2 つ以上が置いたら Warn を 1 回出し、後の物を使う。
        ///        音の機器が抜けたなど、XAudio2 が止まったときは、ここで Error を 1 回出す（作り直さない。それからは音が鳴らない）。
        ///        SetPaused で止めている間は、3D を当てず、聞き手の確かめもしない（Debug の停止と一時停止の間は LateUpdate が動かず、聞き手が置かれないため）。
        void Update();

        /// @brief 主の音量（0〜1。範囲の外か有限でない値はアサートで止め、変えない）。音を消している間（SetMuted）は値を覚えるだけで、主の声は 0 のまま（8c-2c）。
        void SetMasterVolume(float volume);
        [[nodiscard]] float GetMasterVolume() const { return m_masterVolume; }

        /// @brief 音を消すか（Debug の Game の窓の上の帯の「音を消す」。8c-2c）。消している間は主の声の音量を 0 にし、主の音量の値（GetMasterVolume）は変えない
        ///        （消している間の SetMasterVolume は値を覚え、消すのを止めたときに主の声に置く。設定に 0 が残らない）。保存しない。
        /// @note  初期化していなくても印は覚える（Initialize が主の声に当てる）。Finalize で、消していない印に戻す（初期化していなくても）。
        void SetMuted(bool isMuted);
        [[nodiscard]] bool IsMuted() const { return m_isMuted; }

        /// @brief 音の全体を止めるか（true で XAudio2 の処理を止め（StopEngine）、false で続きから鳴らす（StartEngine））。Debug の停止と一時停止の間に、
        ///        Application が止める（8c-2b）。鳴っている声は止めずに残る（再生の状態も声も変えない。止めている間に始めた音は、続きを鳴らすときに鳴る）。
        /// @note  同じ値を続けて渡しても、初期化していなくても、何もしない（Finalize で、止めていない印に戻す）。
        void SetPaused(bool isPaused);
        [[nodiscard]] bool IsPaused() const { return m_isPaused; }

        /// @brief バスの音量（0〜1。範囲の外か有限でない値はアサートで止め、変えない）。
        void SetBusVolume(AudioBus bus, float volume);
        [[nodiscard]] float GetBusVolume(AudioBus bus) const { return m_busVolumes[static_cast<std::size_t>(bus)]; }

        /// @brief GameObject の無い効果音を、使い切りの声で鳴らす（UI の音など。止める口は無く、鳴り終わると声を溜めに戻す）。
        /// @param clip   鳴らす音（nullptr なら何もしない）
        /// @param bus    流すバス
        /// @param volume 音量（0〜1）
        /// @param pitch  音の高さ（周波数の比。0.25〜4）
        /// @param emitter 3D にするなら、出どころ（nullptr なら 3D にしない）。鳴らし始めたときの聞き手で 1 回だけ計算し、その後は動かない
        void PlayOneShot(const std::shared_ptr<const SoundClip>& clip, AudioBus bus = AudioBus::Effects, float volume = 1.0f, float pitch = 1.0f,
            const AudioEmitterSettings* emitter = nullptr);

        /// @brief 鳴っている使い切りの声を全部、音量を下げてから壊す（鳴り終わった声は溜めに残す。初期化していなければ何もしない）。Debug の □（停止）で、
        ///        前の再生の音を次の再生に持ち越さないために、Application が呼ぶ（8c-2b。使い切りの声は Scene の外にあり、Scene を作り直しても止まらない）。
        void StopAllOneShots();

        /// @brief 聞き手の姿勢を置く（AudioListener が LateUpdate で毎フレーム呼ぶ）。
        void SetListener(const AudioListenerPose& pose);

        /// @brief 最後に置かれた聞き手の姿勢（置かれていなければ原点で +Z を向く）。
        [[nodiscard]] const AudioListenerPose& GetListener() const { return m_listener; }

        /// @brief 今、鳴っている使い切りの声の数（テストとデバッグ用）。
        [[nodiscard]] std::size_t GetActiveOneShotCount() const;

        /// @brief 音量を下げてから壊すのを待っている声の数（テストとデバッグ用）。
        [[nodiscard]] std::size_t GetRetiringVoiceCount() const;

        /// @brief 今ある AudioPlayback の声の数（テストとデバッグ用）。
        [[nodiscard]] std::size_t GetPlaybackCount() const { return m_playbacks.size(); }

    private:
        friend class AudioPlayback;

        struct Impl;

        /// @brief AudioPlayback が声を作る（バスに流し、音の高さの上限は 4）。初期化していなければ nullptr。
        [[nodiscard]] IXAudio2SourceVoice* CreateSourceVoice(const SoundFormat& format, AudioBus bus);

        /// @brief 声の今の出力の行列（3D にしないときの既定の行列）を覚える先に読む。
        void ReadDefaultOutputMatrix(IXAudio2SourceVoice& voice, AudioBus bus, std::uint32_t sourceChannelCount, std::span<float> matrix) const;

        /// @brief 声の出力の行列を置く（元のチャンネルの数 × 出力のチャンネルの数）。
        void ApplyOutputMatrix(IXAudio2SourceVoice& voice, AudioBus bus, std::uint32_t sourceChannelCount, std::span<const float> matrix) const;

        /// @brief 3D の行列を計算する（聞き手が無いフレームは false）。
        bool CalculateSpatialMatrix(const AudioEmitterSettings& emitter, std::uint32_t sourceChannelCount, std::span<float> matrix) const;

        /// @brief 鳴っている声を、音量を 0 に下げてから kFadeTime の後の Update で壊す（声が読む音は、それまで持つ）。
        void RetireVoice(IXAudio2SourceVoice& voice, std::shared_ptr<const SoundClip> clip);

        /// @brief AudioPlayback を一覧に入れる・外す（Finalize で残りを壊すためと、Update で 3D を当てるため）。
        void RegisterPlayback(AudioPlayback& playback);
        void UnregisterPlayback(const AudioPlayback& playback);

        /// @brief 一覧の from を to に置き換える（AudioPlayback のムーブ。確保しないので例外を投げない）。
        void ReplacePlayback(const AudioPlayback& from, AudioPlayback& to) noexcept;

        /// @brief 鳴らせるか（初期化していて、XAudio2 が重大な誤りで止まっていない）。止まった後は、声が鳴り終わらないので、鳴らす口と鳴っているかの問い合わせが使う。
        [[nodiscard]] bool CanPlay() const;

        std::unique_ptr<Impl> m_impl; ///< 初期化している間だけある（XAudio2、主の声、バスの声、使い切りの声の溜め）
        float m_masterVolume = 1.0f;
        std::array<float, kAudioBusCount> m_busVolumes = {}; ///< コンストラクタで全部 1 にする（バスを足しても 1 で始まる）
        std::vector<AudioPlayback*> m_playbacks;             ///< 声を持っている AudioPlayback（借用。AudioPlayback が自分で入れ、外す）
        AudioListenerPose m_listener;                        ///< 最後に置かれた聞き手
        std::uint32_t m_listenerCountThisFrame = 0;          ///< このフレームに SetListener を呼んだ数（Update で 0 に戻す）
        bool m_hasListener = false;                          ///< 最後の Update の時点で、聞き手が置かれていたか
        bool m_hasWarnedNoListener = false;
        bool m_hasWarnedManyListeners = false;
        bool m_isPaused = false; ///< SetPaused で止めているか（8c-2b）
        bool m_isMuted = false;  ///< SetMuted で音を消しているか（8c-2c。主の声の音量を 0 にする。主の音量の値は変えない）
    };
} // namespace Engine
