#include "Engine/Graphics/GpuMarkerBlob.h"

namespace Engine::GpuMarkerBlob {
    namespace {
        /// @brief 印の種類（旧来の PIX の PIXEvent_BeginEvent_VarArgs。引数のある BeginEvent）と、種類を置く位置（10〜19 ビット。時刻の 20〜63 ビットは 0）。
        constexpr std::uint64_t kEventTypeBeginVarArgs = 0x001;
        constexpr std::uint64_t kEventTypeMask = 0x3FF;
        constexpr std::uint32_t kEventTypeShift = 10;

        /// @brief 入れ物の終わりの、使わない 8 バイトの数（PIX の PIXEventsReservedTailSpaceQwords）。中身はその手前までに収める。
        constexpr std::size_t kReservedTailQwords = 2;

        /// @brief 広い字の文字列の頭（揃え 0、字の写しの単位 8 バイト（55〜59 ビット）、ANSI でない、近道でない）。
        constexpr std::uint64_t kStringCopyChunkBytes = 8;
        constexpr std::uint32_t kStringCopyChunkShift = 55;
        constexpr std::uint64_t kWideStringInfo = kStringCopyChunkBytes << kStringCopyChunkShift;

        /// @brief 書式の文字列（名前を書式にせず、1 つの引数としてそのまま出す）。
        constexpr wchar_t kFormatString[] = L"%s";

        /// @brief 広い字の文字列を 1 つ積む（字を 4 つずつ詰め、0 の字で終える）。
        void WriteWideString(std::uint64_t*& destination, const std::uint64_t* limit, const wchar_t* text) {
            if (destination >= limit) {
                return; // 入れ物が一杯（この引数は積まない）
            }
            if (text == nullptr) {
                *destination++ = 0;
                return;
            }
            *destination++ = kWideStringInfo;
            while (destination < limit) {
                std::uint64_t packed = 0;
                for (std::uint32_t i = 0; i < 4; ++i) {
                    const std::uint64_t character = static_cast<std::uint16_t>(text[i]);
                    if (character == 0) {
                        *destination++ = packed; // 終わりの 0 の字を含む 8 バイト（4 つちょうどで終わった名前は、次の 8 バイトが全部 0 になる）
                        return;
                    }
                    packed |= character << (16 * i);
                }
                *destination++ = packed;
                text += 4;
            }
        }
    } // namespace

    std::uint32_t EncodeBeginEvent(Buffer& buffer, const wchar_t* name) {
        std::uint64_t* destination = buffer.data();
        const std::uint64_t* const limit = buffer.data() + kQwordCount - kReservedTailQwords;
        *destination++ = (kEventTypeBeginVarArgs & kEventTypeMask) << kEventTypeShift; // 時刻は 0（GPU 側の印は時刻を持たない）
        *destination++ = 0;                                                            // 色（0 = PIX_COLOR_DEFAULT。PIX が選ぶ）
        WriteWideString(destination, limit, kFormatString);
        WriteWideString(destination, limit, name);
        *destination = 0; // 終わりの印（バイト数には数えない）
        return static_cast<std::uint32_t>(static_cast<std::size_t>(destination - buffer.data()) * sizeof(std::uint64_t));
    }
} // namespace Engine::GpuMarkerBlob
