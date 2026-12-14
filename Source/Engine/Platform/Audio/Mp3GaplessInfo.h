#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Engine {
    /// @brief MP3 のファイルの頭のタグ（Xing / Info と、その後ろの LAME の続き）から読んだ、頭と終わりの余りを切るための数。
    /// @note  MP3 は、形式の決まりで、頭にエンコーダーの遅れ（無音）が、終わりに詰め物が付く。LAME の続きを書くエンコーダーは、その 2 つの数を
    ///        タグに書く。ここでは「MP3 のフレーム」を MPEG の音の 1 フレーム、「フレーム」を SoundClip と同じ 1 チャンネルあたりの標本の数とする。
    struct Mp3GaplessInfo {
        std::uint32_t m_taggedFrameCount = 0;  ///< タグに書かれた MP3 のフレームの数（タグのフレームは数えない）
        std::uint32_t m_countedFrameCount = 0; ///< タグのフレームの後ろに並ぶ MP3 のフレームを、バイトの上で数えた数
        std::uint32_t m_samplesPerFrame = 0;   ///< MP3 の 1 フレームのフレームの数（MPEG-1 は 1,152、MPEG-2 と MPEG-2.5 は 576）
        std::uint32_t m_encoderDelay = 0;      ///< エンコーダーの遅れ（頭の余り。0〜4,095 フレーム）
        std::uint32_t m_padding = 0;           ///< 終わりの詰め物（0〜4,095 フレーム）
    };

    /// @brief 解いた MP3 の余りをどうするか（DecideMp3Trim の答え）。
    enum class Mp3TrimKind : std::uint8_t {
        Trim,           ///< 切る（頭を飛ばし、決まった数だけ残す）
        AlreadyTrimmed, ///< もう切れている（何もしない）
        Mismatch,       ///< タグの数と合わない（切らない。途中で切れた、つないだ、書き換えたファイルなど）
    };

    /// @brief 解いた MP3 の、頭から飛ばす数と残す数（DecideMp3Trim の答え）。
    struct Mp3TrimDecision {
        Mp3TrimKind m_kind = Mp3TrimKind::Mismatch;
        std::uint64_t m_skipFrameCount = 0;          ///< 頭から飛ばすフレームの数（Trim のときだけ）
        std::uint64_t m_keepFrameCount = 0;          ///< その後ろに残すフレームの数（Trim のときだけ。1 以上）
        std::uint64_t m_expectedWithTagFrame = 0;    ///< タグのフレームも音として解かれたときの、解いた長さの見込み（ログ用）
        std::uint64_t m_expectedWithoutTagFrame = 0; ///< タグのフレームが解かれなかったときの、解いた長さの見込み（ログ用）
    };

    /// @brief MP3 のファイルのバイトから、余りを切るための数を読む。Media Foundation を使わず、ログも出さない。
    /// @param bytes ファイルの中身（頭の ID3v2 は飛ばす）
    /// @return 切る材料が無ければ std::nullopt（失敗ではない。呼ぶ側は、切らずにそのまま使う）。無いのは次のとき:
    ///         最初の MP3 のフレームが MPEG Layer III でない、Xing / Info のタグが無い、タグにフレームの数が無い、LAME の続きが無い
    ///         （エンコーダーの名前の頭の 4 バイトが印字できる字でない）、遅れと詰め物がどちらも 0、遅れと詰め物の和が全体の長さ以上
    /// @note  タグの CRC は確かめない（タグの位置によって計算の範囲が違う書き手があり、合わないタグが正しいことがある）。
    ///        m_countedFrameCount は、タグのフレームの後ろから、同じ MPEG の版・Layer III・同じ周波数のフレームの頭を、フレームの長さで
    ///        たどって数えた数。終わりの ID3v1 などのバイト、途中で切れたフレーム、長さの決まらないフレーム（フリーフォーマット）で止まる。
    [[nodiscard]] std::optional<Mp3GaplessInfo> ReadMp3GaplessInfo(std::span<const std::byte> bytes);

    /// @brief 解いた音の長さとタグの数から、頭と終わりの余りの切り方を決める。ログは出さない（Warn を出すかは呼ぶ側が決める）。
    /// @param info              ReadMp3GaplessInfo が返した数
    /// @param decodedFrameCount デコーダーが出した音のフレームの数（切る前）
    /// @return 切り方。数えた MP3 のフレームの数がタグと違うか、解いた長さがどの形にも合わなければ Mismatch
    /// @note  決まりは Windows の Media Foundation の MP3 のデコーダーの出し方に合わせてある（Windows 11 で測った）: デコーダーの遅れ 528 フレーム分を
    ///        頭で落とし、Info の印のタグのフレームは無音の 1 フレームとして解き、Xing の印のタグのフレームは解かない。どちらの形かは、
    ///        タグの印でなく解いた長さで見分ける（別の版の Windows で振る舞いが違っても、合う形があれば切れ、無ければ Mismatch になる）。
    [[nodiscard]] Mp3TrimDecision DecideMp3Trim(const Mp3GaplessInfo& info, std::uint64_t decodedFrameCount);
} // namespace Engine
