#include "Engine/Platform/Audio/Mp3GaplessInfo.h"

#include <algorithm>
#include <array>

namespace Engine {
    namespace {
        constexpr std::size_t kId3v2HeaderSize = 10;     ///< "ID3"、版の 2 バイト、旗の 1 バイト、大きさの 4 バイト
        constexpr std::uint32_t kId3v2Magic = 0x494433;  ///< ID3v2 の頭の 3 バイト "ID3"
        constexpr std::uint32_t kId3v2FooterFlag = 0x10; ///< ID3v2 の旗: 終わりに 10 バイトのフッターがある
        constexpr std::size_t kFrameHeaderSize = 4;      ///< MP3 のフレームの頭
        constexpr std::size_t kFrameCrcSize = 2;         ///< 保護のビットが 0 のフレームで、頭とサイド情報の間に入る CRC
        constexpr std::uint32_t kVersionMpeg1 = 3;       ///< 頭の「版」の 2 ビット: MPEG-1（2 は MPEG-2、0 は MPEG-2.5、1 は使われない）
        constexpr std::uint32_t kVersionMpeg2 = 2;
        constexpr std::uint32_t kVersionUnused = 1;
        constexpr std::uint32_t kLayer3 = 1;             ///< 頭の「層」の 2 ビット: Layer III
        constexpr std::uint32_t kChannelModeMono = 3;    ///< 頭の「チャンネルの形」の 2 ビット: モノラル
        constexpr std::size_t kTagIdSize = 4;            ///< タグの印の大きさ
        constexpr std::uint32_t kTagIdXing = 0x58696E67; ///< タグの印 "Xing"（ビッグエンディアンで読んだ値）
        constexpr std::uint32_t kTagIdInfo = 0x496E666F; ///< タグの印 "Info"
        constexpr std::size_t kTagFieldSize = 4;         ///< タグの旗、MP3 のフレームの数、バイトの数、質の欄の大きさ
        constexpr std::size_t kTagTocSize = 100;         ///< タグの位置の表の大きさ
        constexpr std::uint32_t kTagHasFrameCount = 0x1; ///< タグの旗: MP3 のフレームの数がある
        constexpr std::uint32_t kTagHasByteCount = 0x2;  ///< タグの旗: バイトの数がある
        constexpr std::uint32_t kTagHasToc = 0x4;        ///< タグの旗: 位置の表がある
        constexpr std::uint32_t kTagHasQuality = 0x8;    ///< タグの旗: 質の欄がある
        constexpr std::size_t kLameExtensionSize = 36;   ///< LAME の続きの全部（エンコーダーの名前 9 バイトから、タグの CRC まで）
        constexpr std::size_t kEncoderNameCheckSize = 4; ///< エンコーダーの名前の頭の、字かどうかを見るバイトの数
        constexpr std::size_t kDelayPaddingOffset = 21;  ///< LAME の続きの頭から、遅れと詰め物（12 ビットずつ）の 3 バイトまで
        constexpr std::uint32_t kSamplesPerFrameMpeg1 = 1152;
        constexpr std::uint32_t kSamplesPerFrameMpeg2 = 576; ///< MPEG-2 と MPEG-2.5
        constexpr std::uint64_t kDecoderDelay = 528;         ///< MP3 のデコーダーの遅れ（フレーム）

        /// @brief Layer III のビットレート（kbps。番号 1〜14）。番号 0 はフリーフォーマット、15 は使われない。
        constexpr std::array<std::uint32_t, 16> kBitratesMpeg1 = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
        constexpr std::array<std::uint32_t, 16> kBitratesMpeg2 = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 }; ///< MPEG-2 と MPEG-2.5
        /// @brief MPEG-1 の周波数（Hz。番号 0〜2）。MPEG-2 は半分、MPEG-2.5 は 4 分の 1。番号 3 は使われない。
        constexpr std::array<std::uint32_t, 3> kSampleRatesMpeg1 = { 44100, 48000, 32000 };

        /// @brief MP3 のフレームの頭から読んだ物。
        struct FrameHeader {
            std::uint32_t m_versionBits = 0;     ///< 版の 2 ビット
            std::uint32_t m_sampleRateIndex = 0; ///< 周波数の番号
            bool m_isMono = false;
            bool m_hasCrc = false;    ///< 頭の後ろに CRC の 2 バイトがあるか
            std::size_t m_length = 0; ///< フレームの長さ（バイト。頭を含む）
        };

        /// @brief 1 バイトを読む（範囲は呼ぶ側が確かめる）。
        [[nodiscard]] std::uint32_t ReadByte(std::span<const std::byte> bytes, std::size_t position) { return std::to_integer<std::uint32_t>(bytes[position]); }

        /// @brief ビッグエンディアンの 32 ビットを読む（範囲は呼ぶ側が確かめる）。
        [[nodiscard]] std::uint32_t ReadBigEndian32(std::span<const std::byte> bytes, std::size_t position) {
            return (ReadByte(bytes, position) << 24) | (ReadByte(bytes, position + 1) << 16) | (ReadByte(bytes, position + 2) << 8) | ReadByte(bytes, position + 3);
        }

        /// @brief position から size バイトを、limit より前に読めるか。
        [[nodiscard]] bool CanRead(std::size_t position, std::size_t size, std::size_t limit) { return position <= limit && size <= limit - position; }

        /// @brief position にある ID3v2 のタグの大きさ（無ければ 0）。大きさの欄は、7 ビットずつの 4 バイト。
        [[nodiscard]] std::size_t MeasureId3v2(std::span<const std::byte> bytes, std::size_t position) {
            if (!CanRead(position, kId3v2HeaderSize, bytes.size()) ||
                ((ReadByte(bytes, position) << 16) | (ReadByte(bytes, position + 1) << 8) | ReadByte(bytes, position + 2)) != kId3v2Magic) {
                return 0;
            }
            std::size_t bodySize = 0;
            for (std::size_t i = 6; i < kId3v2HeaderSize; ++i) {
                bodySize = (bodySize << 7) | (ReadByte(bytes, position + i) & 0x7F);
            }
            const bool hasFooter = (ReadByte(bytes, position + 5) & kId3v2FooterFlag) != 0;
            return kId3v2HeaderSize + bodySize + (hasFooter ? kId3v2HeaderSize : 0);
        }

        /// @brief position にある MPEG Layer III のフレームの頭を読む。
        /// @return フレームの頭でないか、長さの決まらない頭（フリーフォーマット、使われない番号）なら std::nullopt
        [[nodiscard]] std::optional<FrameHeader> ReadFrameHeader(std::span<const std::byte> bytes, std::size_t position) {
            if (!CanRead(position, kFrameHeaderSize, bytes.size())) {
                return std::nullopt;
            }
            const std::uint32_t word = ReadBigEndian32(bytes, position);
            const std::uint32_t versionBits = (word >> 19) & 0x3;
            const std::uint32_t bitrateIndex = (word >> 12) & 0xF;
            const std::uint32_t sampleRateIndex = (word >> 10) & 0x3;
            const bool isSynchronized = (word >> 21) == 0x7FF; // 頭の 11 ビットが全部 1
            const bool isLayer3 = ((word >> 17) & 0x3) == kLayer3;
            if (!isSynchronized || !isLayer3 || versionBits == kVersionUnused || sampleRateIndex >= kSampleRatesMpeg1.size()) {
                return std::nullopt;
            }
            const bool isMpeg1 = versionBits == kVersionMpeg1;
            const std::uint32_t bitrate = (isMpeg1 ? kBitratesMpeg1 : kBitratesMpeg2)[bitrateIndex] * 1000;
            if (bitrate == 0) {
                return std::nullopt;
            }
            const std::uint32_t sampleRate = kSampleRatesMpeg1[sampleRateIndex] / (isMpeg1 ? 1u : (versionBits == kVersionMpeg2 ? 2u : 4u));
            const std::uint32_t samplesPerFrame = isMpeg1 ? kSamplesPerFrameMpeg1 : kSamplesPerFrameMpeg2;
            const std::uint32_t paddingByte = (word >> 9) & 0x1;
            FrameHeader header;
            header.m_versionBits = versionBits;
            header.m_sampleRateIndex = sampleRateIndex;
            header.m_isMono = ((word >> 6) & 0x3) == kChannelModeMono;
            header.m_hasCrc = ((word >> 16) & 0x1) == 0;
            // 1 フレームのバイトの数 = フレームの長さ（秒）× ビットレート ÷ 8（端数は切り捨て）+ 詰めの 1 バイト
            header.m_length = static_cast<std::size_t>(samplesPerFrame / 8 * bitrate / sampleRate + paddingByte);
            return header;
        }

        /// @brief position の 4 バイトが "Xing" か "Info" か。
        [[nodiscard]] bool IsTagId(std::span<const std::byte> bytes, std::size_t position, std::size_t limit) {
            if (!CanRead(position, kTagIdSize, limit)) {
                return false;
            }
            const std::uint32_t id = ReadBigEndian32(bytes, position);
            return id == kTagIdXing || id == kTagIdInfo;
        }
    } // namespace

    std::optional<Mp3GaplessInfo> ReadMp3GaplessInfo(std::span<const std::byte> bytes) {
        // 頭の ID3v2 を飛ばす（2 つ以上続いていれば、全部。大きさは 10 バイト以上なので、位置は必ず進む）
        std::size_t tagFramePosition = 0;
        for (std::size_t id3Size = MeasureId3v2(bytes, tagFramePosition); id3Size > 0; id3Size = MeasureId3v2(bytes, tagFramePosition)) {
            tagFramePosition += id3Size;
        }
        const std::optional<FrameHeader> tagFrame = ReadFrameHeader(bytes, tagFramePosition);
        if (!tagFrame || !CanRead(tagFramePosition, tagFrame->m_length, bytes.size())) {
            return std::nullopt;
        }
        const std::size_t tagFrameEnd = tagFramePosition + tagFrame->m_length;
        const bool isMpeg1 = tagFrame->m_versionBits == kVersionMpeg1;

        // タグは、サイド情報（音の無いフレームでは全部 0）の後ろにある。CRC の付いたフレームでは、CRC の 2 バイトを数えずに置く書き手と、
        // 数えて置く書き手がありうるので、両方の位置を見る
        const std::size_t sideInfoSize = isMpeg1 ? (tagFrame->m_isMono ? 17u : 32u) : (tagFrame->m_isMono ? 9u : 17u);
        std::size_t cursor = tagFramePosition + kFrameHeaderSize + sideInfoSize;
        if (!IsTagId(bytes, cursor, tagFrameEnd)) {
            cursor += kFrameCrcSize;
            if (!tagFrame->m_hasCrc || !IsTagId(bytes, cursor, tagFrameEnd)) {
                return std::nullopt;
            }
        }
        cursor += kTagIdSize;

        // 旗 → MP3 のフレームの数 → バイトの数 → 位置の表 → 質（どれも、旗が立っている物だけがある）
        if (!CanRead(cursor, kTagFieldSize * 2, tagFrameEnd)) {
            return std::nullopt;
        }
        const std::uint32_t flags = ReadBigEndian32(bytes, cursor);
        if ((flags & kTagHasFrameCount) == 0) {
            return std::nullopt;
        }
        const std::uint32_t taggedFrameCount = ReadBigEndian32(bytes, cursor + kTagFieldSize);
        cursor += kTagFieldSize * 2;
        cursor += (flags & kTagHasByteCount) != 0 ? kTagFieldSize : 0;
        cursor += (flags & kTagHasToc) != 0 ? kTagTocSize : 0;
        cursor += (flags & kTagHasQuality) != 0 ? kTagFieldSize : 0;

        // LAME の続き。続きを書く書き手は、頭にエンコーダーの名前を書く（続きの無いタグでは、そこは 0 のバイトのまま）
        if (!CanRead(cursor, kLameExtensionSize, tagFrameEnd)) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < kEncoderNameCheckSize; ++i) {
            const std::uint32_t character = ReadByte(bytes, cursor + i);
            if (character < 0x20 || character > 0x7E) {
                return std::nullopt;
            }
        }
        const std::uint32_t high = ReadByte(bytes, cursor + kDelayPaddingOffset);
        const std::uint32_t middle = ReadByte(bytes, cursor + kDelayPaddingOffset + 1);
        const std::uint32_t low = ReadByte(bytes, cursor + kDelayPaddingOffset + 2);

        Mp3GaplessInfo info;
        info.m_taggedFrameCount = taggedFrameCount;
        info.m_samplesPerFrame = isMpeg1 ? kSamplesPerFrameMpeg1 : kSamplesPerFrameMpeg2;
        info.m_encoderDelay = (high << 4) | (middle >> 4);
        info.m_padding = ((middle & 0x0F) << 8) | low;
        const std::uint64_t totalFrameCount = static_cast<std::uint64_t>(taggedFrameCount) * info.m_samplesPerFrame;
        if ((info.m_encoderDelay == 0 && info.m_padding == 0) || static_cast<std::uint64_t>(info.m_encoderDelay) + info.m_padding >= totalFrameCount) {
            return std::nullopt;
        }

        // タグのフレームの後ろの MP3 のフレームを数える（タグの数と合うかは DecideMp3Trim が見る）
        std::size_t position = tagFrameEnd;
        for (;;) {
            const std::optional<FrameHeader> frame = ReadFrameHeader(bytes, position);
            const bool isSameStream = frame && frame->m_versionBits == tagFrame->m_versionBits && frame->m_sampleRateIndex == tagFrame->m_sampleRateIndex;
            if (!isSameStream || !CanRead(position, frame->m_length, bytes.size())) {
                break;
            }
            ++info.m_countedFrameCount;
            position += frame->m_length;
        }
        return info;
    }

    Mp3TrimDecision DecideMp3Trim(const Mp3GaplessInfo& info, std::uint64_t decodedFrameCount) {
        Mp3TrimDecision decision;
        const std::uint64_t totalFrameCount = static_cast<std::uint64_t>(info.m_taggedFrameCount) * info.m_samplesPerFrame;
        const std::uint64_t removedFrameCount = static_cast<std::uint64_t>(info.m_encoderDelay) + info.m_padding;
        if (totalFrameCount < kDecoderDelay || removedFrameCount >= totalFrameCount) {
            return decision;
        }
        decision.m_expectedWithTagFrame = totalFrameCount + info.m_samplesPerFrame - kDecoderDelay;
        decision.m_expectedWithoutTagFrame = totalFrameCount - kDecoderDelay;
        if (info.m_countedFrameCount != info.m_taggedFrameCount) {
            return decision;
        }

        // 音の中身は、デコーダーの出す所より「遅れ + 1」フレーム後ろから始まる。タグのフレームも解かれた形では、その前に MP3 の 1 フレーム分の無音がある
        const std::uint64_t keepFrameCount = totalFrameCount - removedFrameCount;
        std::uint64_t skipFrameCount = static_cast<std::uint64_t>(info.m_encoderDelay) + 1;
        if (decodedFrameCount == decision.m_expectedWithTagFrame) {
            skipFrameCount += info.m_samplesPerFrame;
        }
        else if (decodedFrameCount != decision.m_expectedWithoutTagFrame) {
            // もう余りの無い長さなら、デコーダーが自分で切っている
            decision.m_kind = decodedFrameCount == keepFrameCount ? Mp3TrimKind::AlreadyTrimmed : Mp3TrimKind::Mismatch;
            return decision;
        }
        if (skipFrameCount >= decodedFrameCount) {
            return decision;
        }
        // 詰め物が 529 フレームより小さいファイルでは、終わりの音がデコーダーから出てこないので、出た所までを残す
        decision.m_kind = Mp3TrimKind::Trim;
        decision.m_skipFrameCount = skipFrameCount;
        decision.m_keepFrameCount = std::min(keepFrameCount, decodedFrameCount - skipFrameCount);
        return decision;
    }
} // namespace Engine
