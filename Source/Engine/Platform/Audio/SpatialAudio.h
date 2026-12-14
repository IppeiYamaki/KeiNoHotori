#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 3D の音の聞き手の姿勢（ワールドの値。左手系・Y が上・Z が前。AudioListener が Transform から作る）。
    struct AudioListenerPose {
        Vector3 m_position = Vector3::Zero();
        Vector3 m_forward = Vector3::Forward(); ///< 前（長さ 1 でなくてよい。計算のときに直す）
        Vector3 m_up = Vector3::Up();           ///< 上（前と直交していなくてよい。計算のときに直す）
    };

    /// @brief 3D の音の出どころ（ワールドの位置と、距離の減り方）。
    /// @note  音量は、近い距離までは 1、そこから「近い距離 ÷ 距離」で減り、遠い距離の手前の最後の区間で 0 に下がる。
    ///        遠い距離より先は 0。ドップラー（近づく音が高くなること）は使わない。
    struct AudioEmitterSettings {
        Vector3 m_position = Vector3::Zero();
        float m_minDistance = 1.0f;  ///< 近い距離（m。0 より大きい）
        float m_maxDistance = 50.0f; ///< 遠い距離（m。近い距離より大きい）
    };

    /// @brief 3D の音の左右の振りと距離の減りを、出力のチャンネルごとの音量の行列にする（X3DAudio を包む。XAudio2 の声は使わない）。
    /// @note  AudioSystem が 1 つ持ち、Update で 3D の再生に当てる。音を出さずに計算だけできる（テストで使う）。
    ///        行列は XAudio2 の SetOutputMatrix と同じ並び（出力のチャンネル D、元のチャンネル S の値が [D × 元のチャンネルの数 + S]）。
    ///        X3DAudio を include するのは .cpp だけ（中の状態はバイトの列で持つ）。
    class SpatialAudioCalculator final {
    public:
        /// @brief 出力のスピーカーの並びを覚える（X3DAudioInitialize）。
        /// @param speakerChannelMask 出力のチャンネルの印（SPEAKER_FRONT_LEFT などの和。0 ならステレオとみなす）
        /// @param outputChannelCount 出力のチャンネルの数（1〜8）
        /// @return 成功したら true。失敗したら Error を出して false
        [[nodiscard]] bool Initialize(std::uint32_t speakerChannelMask, std::uint32_t outputChannelCount);

        [[nodiscard]] bool IsInitialized() const { return m_outputChannelCount > 0; }

        [[nodiscard]] std::uint32_t GetOutputChannelCount() const { return m_outputChannelCount; }

        /// @brief 元のチャンネルから出力のチャンネルへの音量の行列を作る。
        /// @param listener           聞き手
        /// @param emitter            出どころ
        /// @param sourceChannelCount 元のチャンネルの数（1 か 2。ステレオの 2 つのチャンネルは、どちらも出どころの位置にあるとみなし、足して同じ大きさになるように半分ずつにする）
        /// @param matrix             書く先（元のチャンネルの数 × 出力のチャンネルの数 以上の長さ）
        /// @return 書いたら true。初期化していないか、長さが足りないか、距離が 0 < 近い距離 < 遠い距離 でなければ false（matrix を書き換えない）
        bool Calculate(const AudioListenerPose& listener, const AudioEmitterSettings& emitter, std::uint32_t sourceChannelCount, std::span<float> matrix) const;

    private:
        static constexpr std::size_t kHandleSize = 20; ///< X3DAUDIO_HANDLE_BYTESIZE

        std::array<std::uint8_t, kHandleSize> m_handle = {}; ///< X3DAUDIO_HANDLE
        std::uint32_t m_outputChannelCount = 0;
    };
} // namespace Engine
