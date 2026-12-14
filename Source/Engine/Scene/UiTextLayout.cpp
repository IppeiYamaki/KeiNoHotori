#include "Engine/Scene/UiTextLayout.h"

#include <algorithm>

#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 改行の字か（\n と \r。\r\n は LayoutUiText が 1 つにまとめる）。
        [[nodiscard]] bool IsLineBreak(char32_t codepoint) { return codepoint == U'\n' || codepoint == U'\r'; }

        /// @brief 改行以外の制御文字か（U+0000〜U+001F と U+007F。送りなしで飛ばす）。
        [[nodiscard]] bool IsSkippedControl(char32_t codepoint) { return (codepoint < 0x20 || codepoint == 0x7F) && !IsLineBreak(codepoint); }

        /// @brief 空白か（英字の語の区切り。折った所では、次の行の頭に出さない）。
        [[nodiscard]] bool IsSpace(char32_t codepoint) { return codepoint == U' ' || codepoint == 0x3000; }

        /// @brief 前後のどこでも折ってよい字か（日本語、中国語、韓国語の字と記号、全角の字、絵文字など。U+2E80 から上）。
        [[nodiscard]] bool IsBreakAnywhere(char32_t codepoint) { return codepoint >= 0x2E80; }

        /// @brief 英字の語の字か（空白でも、どこでも折ってよい字でもない字。語の中では折らない）。
        [[nodiscard]] bool IsWordCharacter(char32_t codepoint) { return !IsSpace(codepoint) && !IsBreakAnywhere(codepoint); }

        /// @brief 2 つの字の間が英字の語の中か（そこでは折らない）。
        [[nodiscard]] bool IsInsideWord(char32_t previous, char32_t next) { return IsWordCharacter(previous) && IsWordCharacter(next); }

        /// @brief 1 つの段落（改行で区切った範囲。制御文字を除いた字の位置の列）を、四角の幅で行に分ける。
        void BreakParagraph(std::span<const char32_t> codepoints, std::span<const std::size_t> characters, std::span<const float> widths, float boxWidth,
            bool isWrapEnabled, std::vector<std::vector<std::size_t>>& outLines) {
            const std::size_t count = characters.size();
            if (count == 0) {
                outLines.emplace_back();
                return;
            }
            if (!isWrapEnabled) {
                outLines.emplace_back(characters.begin(), characters.end());
                return;
            }
            const auto at = [&](std::size_t position) { return codepoints[characters[position]]; };
            // その字の前で折る所 breakAt を、禁則か英字の語の中のために、もっと前へ戻すか（禁則は、空白を飛ばした次の行の頭の字と、空白を除いた前の行の
            // 終わりの字で見る。begin は行の頭）
            const auto shouldMoveBreakBack = [&](std::size_t breakAt, std::size_t begin) {
                std::size_t next = breakAt;
                while (next < count && IsSpace(at(next))) {
                    ++next;
                }
                if (next < count && IsLineStartProhibited(at(next))) {
                    return true;
                }
                std::size_t previous = breakAt;
                while (previous > begin && IsSpace(at(previous - 1))) {
                    --previous;
                }
                if (previous > begin && IsLineEndProhibited(at(previous - 1))) {
                    return true;
                }
                return IsInsideWord(at(breakAt - 1), at(breakAt));
            };
            std::size_t lineBegin = 0;
            while (lineBegin < count) {
                // 行の幅が四角の幅を越える最初の字を探す（行の最初の字は、越えても置く）
                std::size_t position = lineBegin;
                float width = 0.0f;
                while (position < count && (position == lineBegin || width + widths[position] <= boxWidth)) {
                    width += widths[position];
                    ++position;
                }
                if (position >= count) {
                    outLines.emplace_back(characters.begin() + static_cast<std::ptrdiff_t>(lineBegin), characters.end());
                    break;
                }
                // 折る所: position の字の前。英字の語の中なら、語の頭まで戻る（語の前の空白か、日本語などの字との境目）。行の頭まで戻るなら
                // （1 行より長い語）、禁則を見ずに語の中で折る
                std::size_t lineEnd = position;
                std::size_t candidate = position;
                while (candidate > lineBegin && IsInsideWord(at(candidate - 1), at(candidate))) {
                    --candidate;
                }
                if (candidate > lineBegin) {
                    // 簡単な禁則: 新しい行の頭の字が行頭禁則の字か、前の行の終わりの字が行末禁則の字である間は、折る所を 1 字ずつ前へ戻す（空白も越えて戻る。
                    // 戻した所が英字の語の中なら、さらに戻す）。戻して前の行が空になるなら、禁則を見ずに元の所で折る
                    const std::size_t original = candidate;
                    while (shouldMoveBreakBack(candidate, lineBegin)) {
                        if (candidate - 1 == lineBegin) {
                            candidate = original;
                            break;
                        }
                        --candidate;
                    }
                    lineEnd = candidate;
                }
                std::size_t nextBegin = lineEnd;
                // 行の終わりの空白は行に残し（幅は揃えのときに除く）、次の行の頭の空白は飛ばす
                while (nextBegin < count && IsSpace(at(nextBegin))) {
                    ++nextBegin;
                }
                outLines.emplace_back(characters.begin() + static_cast<std::ptrdiff_t>(lineBegin), characters.begin() + static_cast<std::ptrdiff_t>(lineEnd));
                lineBegin = nextBegin;
            }
        }
    } // namespace

    bool IsLineStartProhibited(char32_t codepoint) {
        switch (codepoint) {
        // cl-02 終わり括弧類
        case U'\u2019':
        case U'\u201D':
        case U')':
        case U']':
        case U'}':
        case U'\u00BB':
        case U'\u301F':
        case U'\uFF60':
        case U'\u3019':
        case U'\u3017':
        case U'\u300D':
        case U'\u300F':
        case U'\u3011':
        case U'\uFF09':
        case U'\u3015':
        case U'\uFF3D':
        case U'\uFF5D':
        case U'\u3009':
        case U'\u300B':
        // cl-03 ハイフン類
        case U'\u2010':
        case U'\u301C':
        case U'\u30A0':
        case U'\u2013':
        // cl-04 区切り約物
        case U'!':
        case U'?':
        case U'\uFF01':
        case U'\uFF1F':
        case U'\u203C':
        case U'\u2047':
        case U'\u2048':
        case U'\u2049':
        // cl-05 中点類
        case U'\u30FB':
        case U'\uFF1A':
        case U'\uFF1B':
        case U':':
        case U';':
        // cl-06 句点類
        case U'\u3002':
        case U'\uFF0E':
        case U'.':
        // cl-07 読点類
        case U'\u3001':
        case U'\uFF0C':
        case U',':
        // cl-09 繰返し記号
        case U'\u30FD':
        case U'\u30FE':
        case U'\u309D':
        case U'\u309E':
        case U'\u3005':
        case U'\u303B':
        // cl-10 長音記号
        case U'\u30FC':
        // cl-11 小書きの仮名
        case U'\u3041':
        case U'\u3043':
        case U'\u3045':
        case U'\u3047':
        case U'\u3049':
        case U'\u3063':
        case U'\u3083':
        case U'\u3085':
        case U'\u3087':
        case U'\u308E':
        case U'\u3095':
        case U'\u3096':
        case U'\u30A1':
        case U'\u30A3':
        case U'\u30A5':
        case U'\u30A7':
        case U'\u30A9':
        case U'\u30C3':
        case U'\u30E3':
        case U'\u30E5':
        case U'\u30E7':
        case U'\u30EE':
        case U'\u30F5':
        case U'\u30F6':
            return true;
        default:
            // 小書きの片仮名の拡張（ㇰ〜ㇿ）
            return codepoint >= 0x31F0 && codepoint <= 0x31FF;
        }
    }

    bool IsLineEndProhibited(char32_t codepoint) {
        switch (codepoint) {
        // cl-01 始め括弧類
        case U'\u2018':
        case U'\u201C':
        case U'(':
        case U'[':
        case U'{':
        case U'\u00AB':
        case U'\u301D':
        case U'\uFF5F':
        case U'\u3018':
        case U'\u3016':
        case U'\u300C':
        case U'\u300E':
        case U'\u3010':
        case U'\uFF08':
        case U'\u3014':
        case U'\uFF3B':
        case U'\uFF5B':
        case U'\u3008':
        case U'\u300A':
            return true;
        default:
            return false;
        }
    }

    UiTextLayoutResult LayoutUiText(std::span<const char32_t> codepoints, std::span<const float> advances, const FontLineMetrics& lineMetrics,
        const UiTextStyle& style, const Vector2& boxSize) {
        UiTextLayoutResult result;
        if (codepoints.size() != advances.size()) {
            ENGINE_ASSERT(false, "LayoutUiText needs one advance per codepoint.");
            return result;
        }
        if (codepoints.empty()) {
            return result;
        }
        const float fontSize = style.m_fontSize;
        std::vector<float> widths;
        std::vector<std::size_t> characters;
        std::vector<std::vector<std::size_t>> lines;
        // 改行で段落に分け、段落ごとに行に分ける（\r\n は 1 つの改行）
        std::size_t index = 0;
        while (index <= codepoints.size()) {
            characters.clear();
            widths.clear();
            while (index < codepoints.size() && !IsLineBreak(codepoints[index])) {
                if (!IsSkippedControl(codepoints[index])) {
                    characters.push_back(index);
                    widths.push_back(advances[index] * fontSize);
                }
                ++index;
            }
            BreakParagraph(codepoints, characters, widths, boxSize.x, style.m_isWrapEnabled, lines);
            if (index >= codepoints.size()) {
                break;
            }
            if (codepoints[index] == U'\r' && index + 1 < codepoints.size() && codepoints[index + 1] == U'\n') {
                ++index;
            }
            ++index;
        }

        const float lineHeight = (lineMetrics.m_ascent + lineMetrics.m_descent + lineMetrics.m_lineGap) * fontSize * style.m_lineSpacing;
        const float blockHeight = static_cast<float>(lines.size() - 1) * lineHeight + (lineMetrics.m_ascent + lineMetrics.m_descent) * fontSize;
        float top = 0.0f;
        if (style.m_verticalAlignment == UiTextVerticalAlignment::Middle) {
            top = (boxSize.y - blockHeight) * 0.5f;
        }
        else if (style.m_verticalAlignment == UiTextVerticalAlignment::Bottom) {
            top = boxSize.y - blockHeight;
        }
        result.m_lineCount = lines.size();
        for (std::size_t line = 0; line < lines.size(); ++line) {
            const std::vector<std::size_t>& lineCharacters = lines[line];
            // 揃えの行の幅は、行の終わりの空白を除いた送りの和
            std::size_t visibleCount = lineCharacters.size();
            while (visibleCount > 0 && IsSpace(codepoints[lineCharacters[visibleCount - 1]])) {
                --visibleCount;
            }
            float lineWidth = 0.0f;
            for (std::size_t i = 0; i < visibleCount; ++i) {
                lineWidth += advances[lineCharacters[i]] * fontSize;
            }
            float x = 0.0f;
            if (style.m_horizontalAlignment == UiTextHorizontalAlignment::Center) {
                x = (boxSize.x - lineWidth) * 0.5f;
            }
            else if (style.m_horizontalAlignment == UiTextHorizontalAlignment::Right) {
                x = boxSize.x - lineWidth;
            }
            const float baseline = top + lineMetrics.m_ascent * fontSize + static_cast<float>(line) * lineHeight;
            for (const std::size_t character : lineCharacters) {
                result.m_glyphs.push_back(UiTextGlyphPlacement{ character, Vector2(x, baseline) });
                x += advances[character] * fontSize;
            }
        }
        return result;
    }
} // namespace Engine
