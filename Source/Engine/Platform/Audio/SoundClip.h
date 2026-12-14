#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace Engine {
    /// @brief 鳴らせる標本の周波数の下の限り（Hz。XAUDIO2_MIN_SAMPLE_RATE）。音を読む物（WavParser、MediaFoundationDecoder）が同じ限りを見る。
    inline constexpr std::uint32_t kMinimumSoundSampleRate = 1000;
    /// @brief 鳴らせる標本の周波数の上の限り（Hz。XAUDIO2_MAX_SAMPLE_RATE）。
    inline constexpr std::uint32_t kMaximumSoundSampleRate = 200000;
    /// @brief 1 つの音の標本のバイトの数の上の限り（XAUDIO2_MAX_BUFFER_BYTES。声に 1 回で渡せる大きさ）。
    inline constexpr std::size_t kMaximumSoundDataSize = 0x80000000u;

    /// @brief 音の標本の形式（PCM の整数か 32 ビットの浮動小数。チャンネルは 1 か 2）。
    struct SoundFormat {
        std::uint16_t m_channelCount = 0;  ///< 1（モノラル）か 2（ステレオ）
        std::uint32_t m_sampleRate = 0;    ///< 1 秒の標本の数（Hz）
        std::uint16_t m_bitsPerSample = 0; ///< 整数は 8、16、24、32。浮動小数は 32
        bool m_isFloat = false;            ///< 32 ビットの浮動小数か

        /// @brief 1 フレーム（全部のチャンネルの標本 1 つずつ）のバイトの数。
        [[nodiscard]] constexpr std::uint32_t GetBlockAlign() const { return static_cast<std::uint32_t>(m_channelCount) * (m_bitsPerSample / 8u); }

        [[nodiscard]] constexpr bool operator==(const SoundFormat&) const = default;
    };

    /// @brief 読んだ音（形式と標本のバイトの列）。変わらない資産で、AssetManager::LoadSound が作り、AudioPlayback と AudioSource が shared_ptr で共有する。
    /// @note  標本は WAV の data のバイトと同じ並び（8 ビットは符号なし、ほかは符号あり、どれもリトルエンディアン）。WAV の音は元のビットの数の
    ///        まま、Media Foundation で解いた音（MP3 など）は 16 ビット。長さはフレームの大きさで割り切れる。
    ///        XAudio2 の声は、鳴らしている間このバイトを読むので、声を壊すまで手放さない（AudioPlayback が shared_ptr で持つ）。
    class SoundClip final {
    public:
        /// @param name 表示用の名前（AssetManager::LoadSound で読んだ物は、Game が書いた相対パス。UTF-8）
        SoundClip(SoundFormat format, std::vector<std::byte> samples, std::string name = {}) : m_format(format), m_samples(std::move(samples)), m_name(std::move(name)) {}

        [[nodiscard]] const SoundFormat& GetFormat() const { return m_format; }

        /// @brief 表示用の名前（インスペクターとコードとしてコピー用。空のこともある）。
        [[nodiscard]] const std::string& GetName() const { return m_name; }

        /// @brief 標本のバイトの列。
        [[nodiscard]] std::span<const std::byte> GetSamples() const { return m_samples; }

        /// @brief フレームの数（1 チャンネルあたりの標本の数）。
        [[nodiscard]] std::uint32_t GetFrameCount() const {
            const std::uint32_t blockAlign = m_format.GetBlockAlign();
            return blockAlign > 0 ? static_cast<std::uint32_t>(m_samples.size() / blockAlign) : 0u;
        }

        /// @brief 長さ（秒）。
        [[nodiscard]] float GetDuration() const {
            return m_format.m_sampleRate > 0 ? static_cast<float>(static_cast<double>(GetFrameCount()) / static_cast<double>(m_format.m_sampleRate)) : 0.0f;
        }

    private:
        SoundFormat m_format;
        std::vector<std::byte> m_samples;
        std::string m_name;
    };
} // namespace Engine
