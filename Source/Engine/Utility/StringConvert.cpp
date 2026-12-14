#include "Engine/Utility/StringConvert.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

#include <Windows.h>

namespace Engine {
    namespace {
        /// @brief cp932（Shift-JIS の Windows の形）のコードページ。
        constexpr UINT kCp932CodePage = 932;

        /// @brief 対になっていないサロゲートを置き換える字（REPLACEMENT CHARACTER）。
        constexpr char32_t kReplacementCharacter = 0xFFFD;

        /// @brief UTF-8 の文字列を UTF-16 にする（TryUtf8ToPath と TryUtf8ToCp932 が使う）。
        /// @return 空なら空。正しい UTF-8 でないか、長さが INT_MAX を超えたら std::nullopt
        [[nodiscard]] std::optional<std::wstring> TryUtf8ToWide(std::string_view utf8) {
            // MultiByteToWideChar は長さ 0 で失敗する（0 を返す）ので、空は先に扱う（空の名前を「正しくない UTF-8」と言わないため）
            if (utf8.empty()) {
                return std::wstring();
            }
            if (utf8.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
                return std::nullopt;
            }
            // MB_ERR_INVALID_CHARS で、正しくない UTF-8（Shift-JIS のバイトや、途中で切れた文字）を断る（無ければ U+FFFD に置き換わる）
            const int utf8Length = static_cast<int>(utf8.size());
            const int wideLength = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), utf8Length, nullptr, 0);
            if (wideLength <= 0) {
                return std::nullopt;
            }
            std::wstring wide(static_cast<std::size_t>(wideLength), L'\0');
            if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), utf8Length, wide.data(), wideLength) != wideLength) {
                return std::nullopt;
            }
            return wide;
        }
    } // namespace

    std::string WideToUtf8(std::wstring_view text) {
        // WideCharToMultiByte は長さ 0 で失敗する（0 を返す）ので、空は先に扱う
        if (text.empty() || text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            return std::string();
        }
        // WC_ERR_INVALID_CHARS を付けないので、対になっていないサロゲートは U+FFFD に置き換わる（失敗しない）
        const int wideLength = static_cast<int>(text.size());
        const int utf8Length = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), wideLength, nullptr, 0, nullptr, nullptr);
        if (utf8Length <= 0) {
            return std::string();
        }
        std::string utf8(static_cast<std::size_t>(utf8Length), '\0');
        if (::WideCharToMultiByte(CP_UTF8, 0, text.data(), wideLength, utf8.data(), utf8Length, nullptr, nullptr) != utf8Length) {
            return std::string();
        }
        return utf8;
    }

    std::u32string DecodeUtf16(std::wstring_view text) {
        std::u32string codepoints;
        codepoints.reserve(text.size());
        for (std::size_t index = 0; index < text.size(); ++index) {
            const char32_t unit = static_cast<char32_t>(static_cast<std::uint16_t>(text[index]));
            const bool isHighSurrogate = unit >= 0xD800 && unit <= 0xDBFF;
            const bool isLowSurrogate = unit >= 0xDC00 && unit <= 0xDFFF;
            if (isHighSurrogate && index + 1 < text.size()) {
                const char32_t next = static_cast<char32_t>(static_cast<std::uint16_t>(text[index + 1]));
                if (next >= 0xDC00 && next <= 0xDFFF) {
                    // 上位と下位のサロゲートの 10 ビットずつを合わせ、U+10000 からの番号にする
                    codepoints.push_back(0x10000 + ((unit - 0xD800) << 10) + (next - 0xDC00));
                    ++index;
                    continue;
                }
            }
            codepoints.push_back((isHighSurrogate || isLowSurrogate) ? kReplacementCharacter : unit);
        }
        return codepoints;
    }

    std::optional<std::filesystem::path> TryUtf8ToPath(std::string_view utf8) {
        std::optional<std::wstring> wide = TryUtf8ToWide(utf8);
        if (!wide) {
            return std::nullopt;
        }
        return std::filesystem::path(std::move(*wide));
    }

    std::optional<std::string> TryUtf8ToCp932(std::string_view utf8) {
        const std::optional<std::wstring> wide = TryUtf8ToWide(utf8);
        if (!wide) {
            return std::nullopt;
        }
        // WideCharToMultiByte は長さ 0 で失敗する（0 を返す）ので、空は先に扱う
        if (wide->empty()) {
            return std::string();
        }
        // cp932 に無い字は既定の字（?）に置き換わるので、置き換えが起きたら失敗にする。WC_NO_BEST_FIT_CHARS で、近い字への置き換えもしない
        const int wideLength = static_cast<int>(wide->size());
        BOOL isDefaultCharUsed = FALSE;
        const int cp932Length = ::WideCharToMultiByte(kCp932CodePage, WC_NO_BEST_FIT_CHARS, wide->data(), wideLength, nullptr, 0, nullptr, &isDefaultCharUsed);
        if (cp932Length <= 0 || isDefaultCharUsed) {
            return std::nullopt;
        }
        std::string cp932(static_cast<std::size_t>(cp932Length), '\0');
        isDefaultCharUsed = FALSE;
        if (::WideCharToMultiByte(kCp932CodePage, WC_NO_BEST_FIT_CHARS, wide->data(), wideLength, cp932.data(), cp932Length, nullptr, &isDefaultCharUsed) != cp932Length ||
            isDefaultCharUsed) {
            return std::nullopt;
        }
        return cp932;
    }

    std::string Cp932ToUtf8(std::string_view cp932) {
        // MultiByteToWideChar は長さ 0 で失敗する（0 を返す）ので、空は先に扱う
        if (cp932.empty() || cp932.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            return std::string();
        }
        // MB_ERR_INVALID_CHARS を付けないので、途中で切れた 2 バイトの字は「・」（U+30FB）に置き換わる（失敗しない）
        const int cp932Length = static_cast<int>(cp932.size());
        const int wideLength = ::MultiByteToWideChar(kCp932CodePage, 0, cp932.data(), cp932Length, nullptr, 0);
        if (wideLength <= 0) {
            return std::string();
        }
        std::wstring wide(static_cast<std::size_t>(wideLength), L'\0');
        if (::MultiByteToWideChar(kCp932CodePage, 0, cp932.data(), cp932Length, wide.data(), wideLength) != wideLength) {
            return std::string();
        }
        return WideToUtf8(wide);
    }
} // namespace Engine
