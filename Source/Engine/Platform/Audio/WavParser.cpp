#include "Engine/Platform/Audio/WavParser.h"

#include <array>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        constexpr std::uint16_t kFormatPcm = 0x0001;        ///< WAVE_FORMAT_PCM
        constexpr std::uint16_t kFormatIeeeFloat = 0x0003;  ///< WAVE_FORMAT_IEEE_FLOAT
        constexpr std::uint16_t kFormatExtensible = 0xFFFE; ///< WAVE_FORMAT_EXTENSIBLE
        constexpr std::size_t kRiffHeaderSize = 12;         ///< "RIFF"、長さ、"WAVE"
        constexpr std::size_t kChunkHeaderSize = 8;         ///< チャンクの名前と長さ
        constexpr std::size_t kFmtMinimumSize = 16;         ///< WAVEFORMAT + wBitsPerSample
        constexpr std::size_t kFmtExtensibleSize = 40;      ///< WAVEFORMATEXTENSIBLE

        /// @brief KSDATAFORMAT_SUBTYPE_PCM などの GUID の、頭の 2 バイト（形式の番号）の後ろの 14 バイト。
        constexpr std::array<std::uint8_t, 14> kSubFormatGuidTail = { 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };

        /// @brief リトルエンディアンの 16 ビットを読む（範囲は呼ぶ側が確かめる）。
        [[nodiscard]] std::uint16_t ReadU16(std::span<const std::byte> bytes, std::size_t position) {
            return static_cast<std::uint16_t>(std::to_integer<std::uint16_t>(bytes[position]) | (std::to_integer<std::uint16_t>(bytes[position + 1]) << 8));
        }

        /// @brief リトルエンディアンの 32 ビットを読む（範囲は呼ぶ側が確かめる）。
        [[nodiscard]] std::uint32_t ReadU32(std::span<const std::byte> bytes, std::size_t position) {
            return std::to_integer<std::uint32_t>(bytes[position]) | (std::to_integer<std::uint32_t>(bytes[position + 1]) << 8) |
                (std::to_integer<std::uint32_t>(bytes[position + 2]) << 16) | (std::to_integer<std::uint32_t>(bytes[position + 3]) << 24);
        }

        /// @brief 4 バイトの名前が text と同じか（範囲は呼ぶ側が確かめる）。
        [[nodiscard]] bool IsTag(std::span<const std::byte> bytes, std::size_t position, std::string_view text) {
            for (std::size_t i = 0; i < 4; ++i) {
                if (std::to_integer<char>(bytes[position + i]) != text[i]) {
                    return false;
                }
            }
            return true;
        }

        /// @brief 読めなかった理由とバイトの位置。
        struct ParseError {
            std::string m_reason;
            std::size_t m_position = 0;
        };

        /// @brief fmt のチャンクを形式にする。
        /// @return 読めない形式なら std::nullopt で、error に理由を入れる
        [[nodiscard]] std::optional<SoundFormat> TryReadFormat(std::span<const std::byte> bytes, std::size_t position, std::size_t size, ParseError& error) {
            if (size < kFmtMinimumSize) {
                error = { std::format("the fmt chunk is {} bytes, but it needs at least {} bytes", size, kFmtMinimumSize), position };
                return std::nullopt;
            }
            std::uint16_t formatTag = ReadU16(bytes, position);
            const std::uint16_t channelCount = ReadU16(bytes, position + 2);
            const std::uint32_t sampleRate = ReadU32(bytes, position + 4);
            const std::uint16_t blockAlign = ReadU16(bytes, position + 12);
            const std::uint16_t bitsPerSample = ReadU16(bytes, position + 14);

            if (formatTag == kFormatExtensible) {
                if (size < kFmtExtensibleSize) {
                    error = { std::format("the fmt chunk of WAVE_FORMAT_EXTENSIBLE is {} bytes, but it needs {} bytes", size, kFmtExtensibleSize), position };
                    return std::nullopt;
                }
                const std::uint16_t validBits = ReadU16(bytes, position + 18);
                // SubFormat の GUID は、頭の 2 バイトが形式の番号で、後ろの 14 バイトが決まった値
                const std::size_t guidPosition = position + 24;
                for (std::size_t i = 0; i < kSubFormatGuidTail.size(); ++i) {
                    if (std::to_integer<std::uint8_t>(bytes[guidPosition + 2 + i]) != kSubFormatGuidTail[i]) {
                        error = { "the SubFormat GUID of WAVE_FORMAT_EXTENSIBLE is not a standard format (only PCM and IEEE float can be read)", guidPosition };
                        return std::nullopt;
                    }
                }
                formatTag = ReadU16(bytes, guidPosition);
                if (validBits != 0 && validBits != bitsPerSample) {
                    error = { std::format("{} valid bits in a {}-bit container are not supported (the valid bits must fill the container)", validBits, bitsPerSample), position + 18 };
                    return std::nullopt;
                }
            }

            if (formatTag != kFormatPcm && formatTag != kFormatIeeeFloat) {
                error = { std::format("the format tag 0x{:04X} is not supported (only PCM and IEEE float can be read; convert ADPCM, xWMA or MP3 to PCM)", formatTag), position };
                return std::nullopt;
            }
            const bool isFloat = formatTag == kFormatIeeeFloat;
            if (channelCount < 1 || channelCount > 2) {
                error = { std::format("{} channels are not supported (only mono and stereo can be read)", channelCount), position + 2 };
                return std::nullopt;
            }
            if (sampleRate < kMinimumSoundSampleRate || sampleRate > kMaximumSoundSampleRate) {
                error = { std::format("the sample rate {} Hz is outside {}..{} Hz", sampleRate, kMinimumSoundSampleRate, kMaximumSoundSampleRate), position + 4 };
                return std::nullopt;
            }
            const bool isSupportedBits = isFloat ? bitsPerSample == 32 : (bitsPerSample == 8 || bitsPerSample == 16 || bitsPerSample == 24 || bitsPerSample == 32);
            if (!isSupportedBits) {
                error = { std::format("{} bits per sample are not supported for {} (PCM: 8, 16, 24 or 32; IEEE float: 32)", bitsPerSample, isFloat ? "IEEE float" : "PCM"), position + 14 };
                return std::nullopt;
            }
            const SoundFormat format{ channelCount, sampleRate, bitsPerSample, isFloat };
            if (blockAlign != format.GetBlockAlign()) {
                error = { std::format("the block align {} does not match {} channels of {} bits ({} bytes)", blockAlign, channelCount, bitsPerSample, format.GetBlockAlign()), position + 12 };
                return std::nullopt;
            }
            return format;
        }
    } // namespace

    std::optional<SoundClip> TryParseWav(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath) {
        const std::string sourceText = PathToUtf8(sourcePath);
        const auto fail = [&sourceText](const ParseError& error) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the WAV sound ({}): {} at byte {}.", sourceText, error.m_reason, error.m_position));
            return std::optional<SoundClip>();
        };

        if (bytes.size() < kRiffHeaderSize || !IsTag(bytes, 0, "RIFF") || !IsTag(bytes, 8, "WAVE")) {
            return fail({ "the file does not start with \"RIFF\" and \"WAVE\"", 0 });
        }

        std::optional<SoundFormat> format;
        std::size_t dataPosition = 0;
        std::size_t dataSize = 0;
        bool hasData = false;
        std::size_t position = kRiffHeaderSize;
        while (bytes.size() - position >= kChunkHeaderSize) {
            const std::size_t chunkPosition = position;
            const std::size_t bodyPosition = position + kChunkHeaderSize;
            const std::size_t declaredSize = ReadU32(bytes, position + 4);
            const std::size_t remainingSize = bytes.size() - bodyPosition;
            // fmt と data は、最初の物だけを使う
            if (IsTag(bytes, chunkPosition, "fmt ") && !format) {
                if (declaredSize > remainingSize) {
                    return fail({ std::format("the fmt chunk is {} bytes, but only {} bytes are left", declaredSize, remainingSize), chunkPosition });
                }
                ParseError error;
                format = TryReadFormat(bytes, bodyPosition, declaredSize, error);
                if (!format) {
                    return fail(error);
                }
            }
            else if (IsTag(bytes, chunkPosition, "data") && !hasData) {
                hasData = true;
                dataPosition = bodyPosition;
                dataSize = declaredSize;
                if (dataSize > remainingSize) {
                    ENGINE_LOG_WARN(std::format("the data chunk of the WAV sound is {} bytes, but only {} bytes are left in the file; the rest is not used ({}).", dataSize, remainingSize, sourceText));
                    dataSize = remainingSize;
                }
            }
            // ほかのチャンクは飛ばす。長さがファイルを超えるチャンクの後ろには、読める物が無い
            if (declaredSize > remainingSize) {
                break;
            }
            // 奇数の長さのチャンクの後ろには、詰め物が 1 バイトある（ファイルの終わりなら無いこともある）
            position = bodyPosition + declaredSize + (declaredSize % 2);
            if (position > bytes.size()) {
                break;
            }
        }

        if (!format) {
            return fail({ "the file has no fmt chunk", position });
        }
        if (!hasData) {
            return fail({ "the file has no data chunk", position });
        }
        const std::size_t blockAlign = format->GetBlockAlign();
        if (dataSize % blockAlign != 0) {
            ENGINE_LOG_WARN(std::format("the data chunk of the WAV sound is {} bytes, which is not a multiple of the frame size {}; the last {} bytes are not used ({}).", dataSize, blockAlign, dataSize % blockAlign, sourceText));
            dataSize -= dataSize % blockAlign;
        }
        if (dataSize == 0) {
            return fail({ "the data chunk has no samples", dataPosition });
        }
        if (dataSize > kMaximumSoundDataSize) {
            return fail({ std::format("the data chunk is {} bytes, but at most {} bytes can be played", dataSize, kMaximumSoundDataSize), dataPosition });
        }
        const auto dataBegin = bytes.begin() + static_cast<std::ptrdiff_t>(dataPosition);
        std::vector<std::byte> samples(dataBegin, dataBegin + static_cast<std::ptrdiff_t>(dataSize));
        return SoundClip(*format, std::move(samples), sourceText);
    }
} // namespace Engine
