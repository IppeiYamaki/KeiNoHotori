#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Graphics/Resources/FontTypes.h"
#include "Engine/Utility/Math/Vector2.h"

namespace Engine {
    /// @brief 画面の字の、行の中の横の揃え。
    enum class UiTextHorizontalAlignment : std::uint8_t {
        Left,   ///< 左に寄せる
        Center, ///< 真ん中に寄せる
        Right,  ///< 右に寄せる
    };

    /// @brief 画面の字の、四角の中の縦の揃え（字の塊全体）。
    enum class UiTextVerticalAlignment : std::uint8_t {
        Top,    ///< 上に寄せる
        Middle, ///< 真ん中に寄せる
        Bottom, ///< 下に寄せる
    };

    /// @brief 字の並べ方の決まり（UiText の値。単位は基準の解像度の画素）。
    struct UiTextStyle {
        float m_fontSize = 32.0f;   ///< 1 em の大きさ（0 より大きい）
        float m_lineSpacing = 1.0f; ///< 行の間隔の倍率（字体の行の高さに掛ける。0 より大きい）
        UiTextHorizontalAlignment m_horizontalAlignment = UiTextHorizontalAlignment::Left;
        UiTextVerticalAlignment m_verticalAlignment = UiTextVerticalAlignment::Top;
        bool m_isWrapEnabled = true; ///< 四角の幅で折り返すか（false なら、改行の所だけで行を変える）
    };

    /// @brief 並べた 1 字の位置。
    struct UiTextGlyphPlacement {
        std::size_t m_index = 0; ///< 字の番号の列の中の位置
        Vector2 m_origin;        ///< 字の基準線の原点（四角の左上が原点、x は右、y は下。基準の解像度の画素）
    };

    /// @brief 字の並べ方の結果。
    struct UiTextLayoutResult {
        std::vector<UiTextGlyphPlacement> m_glyphs; ///< 並べた字（改行と制御文字は入らない。空白は入るが、折った所で次の行の頭に出さない空白は入らない）。列の順
        std::size_t m_lineCount = 0;                ///< 行の数（空の行も数える。空の文は 0）
    };

    /// @brief 字の番号の列を、四角の中に行送り・折り返し・禁則・揃えで並べる（UiText が毎フレーム呼ぶ。状態を持たない）。
    /// @param codepoints  字（Unicode のコードポイント）。改行は \n、\r\n、\r。ほかの制御文字（U+0000〜U+001F と U+007F。タブを含む）は送りなしで飛ばす
    /// @param advances    字ごとの送りの幅（1 em に対する割合。codepoints と同じ数。制御文字の分は使わない）
    /// @param lineMetrics 字体の行の箱（1 em に対する割合）
    /// @param style       字の大きさ、行の間隔、揃え、折り返し
    /// @param boxSize     四角の大きさ（基準の解像度の画素）
    /// @return 並べた字と行の数。codepoints と advances の数が違うときは、アサートして空
    /// @note  行の高さ = (ascent + descent + lineGap) × 字の大きさ × 行の間隔の倍率。1 行目の基準線は、字の塊の上から ascent × 字の大きさ。
    ///        字の塊の高さ = (行の数 − 1) × 行の高さ + (ascent + descent) × 字の大きさ で、縦の揃えに使う。
    ///        折り返し: 行の幅が四角の幅を越える字の前で折る。折ってよい所は、字と字の間（どちらかが日本語などの字）と、英字の語の前の空白
    ///        （英字の語が 1 行より長いときだけ、語の中で折る）。折った所の空白は、次の行の頭に出さない。どの行にも少なくとも 1 字を置く。
    ///        簡単な禁則: 新しい行の頭の字（空白を飛ばした字）が行頭禁則の字か、前の行の終わりの字（空白を除いた字）が行末禁則の字である間は、折る所を 1 字ずつ前へ戻す（追い出し。空白も越えて戻る）。
    ///        戻して前の行が空になるときは、禁則を見ずに元の所で折る。ぶら下げはしない。
    ///        横の揃えの行の幅は、行の終わりの空白を除いた送りの和。はみ出した字は、そのまま四角の外に置く。
    [[nodiscard]] UiTextLayoutResult LayoutUiText(std::span<const char32_t> codepoints, std::span<const float> advances, const FontLineMetrics& lineMetrics,
        const UiTextStyle& style, const Vector2& boxSize);

    /// @brief 行の頭に来てはいけない字か（JLREQ の行頭禁則: 終わり括弧類、ハイフン類、区切り約物、中点類、句点類、読点類、繰返し記号、長音記号、小書きの仮名）。
    [[nodiscard]] bool IsLineStartProhibited(char32_t codepoint);

    /// @brief 行の終わりに来てはいけない字か（JLREQ の行末禁則: 始め括弧類）。
    [[nodiscard]] bool IsLineEndProhibited(char32_t codepoint);
} // namespace Engine
