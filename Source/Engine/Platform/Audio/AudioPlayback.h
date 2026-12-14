#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "Engine/Platform/Audio/AudioBus.h"
#include "Engine/Platform/Audio/SpatialAudio.h"
#include "Engine/Utility/Math/Vector3.h"

struct IXAudio2SourceVoice;

namespace Engine {
    class AudioSystem;
    class SoundClip;

    /// @brief 1 つの音を鳴らす持ち手（XAudio2 の声 1 つ。RAII で、ムーブだけできる）。
    /// @note  AudioSource が中に持つ。シーンをまたいで鳴らす BGM は、Game のサービスがこれを直接持つ（IGame::OnFinalize までに手放す）。
    ///        音（SoundClip）は shared_ptr で持ち、声を壊すまで手放さない（声は鳴らしている間、音のバイトを読む）。
    ///        音量、高さ、ループ、3D の設定は声と別に覚え、Initialize で作り直した声にも当てる。
    ///        AudioSystem を初期化していない（音の機器が無い）ときは、Initialize が false を返し、ほかの口は何もしない（ログも出さない）。
    ///        止める、一時停止、鳴っている音の鳴らし直し、鳴っている声を壊すときは、音量を 0 に下げてから（XAudio2 がなめらかに下げる）、
    ///        AudioSystem::kFadeTime の後の AudioSystem::Update で行う（波形が途中で切れて、ぷつっと鳴らないように）。鳴らし直しの音は、その分だけ遅れて鳴る。
    ///        メインのスレッドからだけ使う。
    class AudioPlayback final {
    public:
        AudioPlayback() = default;
        ~AudioPlayback(); ///< Reset を呼ぶ
        AudioPlayback(AudioPlayback&& other) noexcept;
        AudioPlayback& operator=(AudioPlayback&& other) noexcept;
        AudioPlayback(const AudioPlayback&) = delete;
        AudioPlayback& operator=(const AudioPlayback&) = delete;

        /// @brief 音の声を作る（前の声は壊す）。鳴らすのは Play。
        /// @param system 音の土台（借用。この持ち手より長く生きるか、先に Finalize されること）
        /// @param clip   鳴らす音（nullptr なら声を作らずに false）
        /// @param bus    流すバス
        /// @return 声を作ったら true。AudioSystem を初期化していないか、声を作れなければ false（作れないときは AudioSystem が Error を出す）
        bool Initialize(AudioSystem& system, std::shared_ptr<const SoundClip> clip, AudioBus bus = AudioBus::Effects);

        /// @brief 止めて声を壊し、音を手放す（設定は残す）。何度呼んでもよい。
        void Reset();

        /// @brief 声があるか（Initialize が成功し、Reset していないか）。
        [[nodiscard]] bool HasVoice() const { return m_voice != nullptr; }

        /// @brief 頭から鳴らす（鳴っていれば頭に戻す。一時停止も解く）。
        void Play();

        /// @brief 止める（次の Play は頭から）。
        void Stop();

        /// @brief 今の位置で止める（Resume で続きから鳴る）。鳴っていなければ何もしない。
        void Pause();

        /// @brief Pause で止めた所から鳴らす。
        void Resume();

        /// @brief 鳴っているか（一時停止の間と、鳴り終わった後は false）。
        [[nodiscard]] bool IsPlaying() const;

        /// @brief 一時停止しているか。
        [[nodiscard]] bool IsPaused() const { return m_voice != nullptr && m_isPaused; }

        /// @brief ループするか（既定は off）。on にしたのは次の Play から効く。鳴っている間に off にすると、今の回の終わりで止まる。
        void SetLooping(bool isLooping);
        [[nodiscard]] bool IsLooping() const { return m_isLooping; }

        /// @brief 音量（0〜1。既定 1。範囲の外か有限でない値はアサートで止め、変えない）。
        void SetVolume(float volume);
        [[nodiscard]] float GetVolume() const { return m_volume; }

        /// @brief 音の高さ（周波数の比。0.25〜4。既定 1。2 で 1 オクターブ上がり、速く終わる。範囲の外か有限でない値はアサートで止め、変えない）。
        void SetPitch(float pitch);
        [[nodiscard]] float GetPitch() const { return m_pitch; }

        /// @brief 3D にするか（既定は off）。on なら、AudioSystem::Update が毎フレーム、聞き手からの左右と減りを当てる。off に戻すと既定の左右（中央）に戻す。
        void SetSpatial(bool isSpatial);
        [[nodiscard]] bool IsSpatial() const { return m_isSpatial; }

        /// @brief 3D の出どころの位置（ワールド。AudioSource は LateUpdate で毎フレーム置く）。
        void SetEmitterPosition(const Vector3& position) { m_emitter.m_position = position; }

        /// @brief 3D の距離の減り方（近い距離は 0 より大きく、遠い距離は近い距離より大きい。外れた値はアサートで止め、変えない）。
        void SetDistanceRange(float minDistance, float maxDistance);

        /// @brief 3D の出どころ（位置と距離）。
        [[nodiscard]] const AudioEmitterSettings& GetEmitter() const { return m_emitter; }

        /// @brief 持っている音（Initialize の前と Reset の後は nullptr）。
        [[nodiscard]] const std::shared_ptr<const SoundClip>& GetClip() const { return m_clip; }

        [[nodiscard]] AudioBus GetBus() const { return m_bus; }

    private:
        friend class AudioSystem;

        /// @brief 音量を 0 に下げた後に行うこと。
        enum class PendingFade : std::uint8_t {
            None,
            Stop,    ///< 止めて入れ物を捨てる
            Pause,   ///< 今の位置で止める
            Restart, ///< 頭から鳴らし直す
        };

        /// @brief 声が音を出しているか（XAudio2 で動いていて、入れ物が残っている。音量を下げている途中も true）。
        [[nodiscard]] bool IsSounding() const;

        /// @brief 音量を 0 に下げ始め、終わった後に行うことを覚える（下げている途中なら、行うことだけ替える）。
        void BeginFade(PendingFade action);

        /// @brief 下げ終わった後に行う（AudioSystem::Update が kFadeTime の後に呼ぶ）。
        void CompleteFade();

        /// @brief 音の全部を積み直して頭から鳴らし、音量を戻す。
        void StartFromHead();

        /// @brief 声の行列の大きさ（元のチャンネル 2 × 出力のチャンネル 8）。
        static constexpr std::size_t kMaxMatrixSize = 16;

        /// @brief ほかの持ち手の中身を写し、ほかの持ち手を空にする（AudioSystem の一覧も付け替える）。
        void MoveFrom(AudioPlayback& other) noexcept;

        /// @brief 3D の左右と減りを当てる（AudioSystem::Update と Play が呼ぶ。聞き手が無ければ既定の左右）。
        void ApplySpatial();

        /// @brief 既定の左右（中央）に戻す。
        void ApplyDefaultMatrix();

        /// @brief AudioSystem::Finalize が、残っていた声を壊した後に呼ぶ（この持ち手は声の無い物になる）。
        void DetachBySystem();

        AudioSystem* m_system = nullptr;         ///< 借用。声がある間だけ
        IXAudio2SourceVoice* m_voice = nullptr;  ///< 持つ（Reset で DestroyVoice）
        std::shared_ptr<const SoundClip> m_clip; ///< 声が読む音（声より後に手放す）
        AudioBus m_bus = AudioBus::Effects;
        std::array<float, kMaxMatrixSize> m_defaultMatrix = {}; ///< 声を作ったときの出力の行列（3D にしないときの左右）
        AudioEmitterSettings m_emitter;
        float m_volume = 1.0f;
        float m_pitch = 1.0f;
        bool m_isLooping = false;
        bool m_isSpatial = false;
        bool m_isStarted = false; ///< Play してから Stop するまで（鳴り終わっても true のまま。鳴っているかは声の状態で見る）
        bool m_isPaused = false;
        bool m_isVoiceRunning = false;  ///< XAudio2 の声を Start した後、Stop するまで
        bool m_restartOnResume = false; ///< 鳴らし直しを待つ間に一時停止した（Resume で頭から鳴らす）
        PendingFade m_pendingFade = PendingFade::None;
        std::chrono::steady_clock::time_point m_fadeStart; ///< 音量を下げ始めた時刻
    };
} // namespace Engine
