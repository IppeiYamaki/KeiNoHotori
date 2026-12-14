#include "Engine/Utility/Base64.h"

#include <array>
#include <cstddef>

namespace Engine {
    namespace {
        /// @brief 表に無い字の印。
        constexpr std::uint8_t kInvalidDigit = 0xFF;

        /// @brief 標準の字の表（並びの位置が 6 ビットの値）。
        constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

        /// @brief 字（0〜255）から 6 ビットの値を引く表（標準の字の表。`=` と表に無い字は kInvalidDigit）。
        constexpr std::array<std::uint8_t, 256> MakeDecodeTable() {
            std::array<std::uint8_t, 256> table{};
            table.fill(kInvalidDigit);
            for (std::size_t i = 0; i < kAlphabet.size(); ++i) {
                table[static_cast<unsigned char>(kAlphabet[i])] = static_cast<std::uint8_t>(i);
            }
            return table;
        }

        constexpr std::array<std::uint8_t, 256> kDecodeTable = MakeDecodeTable();
    } // namespace

    std::optional<std::vector<std::uint8_t>> TryDecodeBase64(std::string_view text) {
        if (text.size() % 4 != 0) {
            return std::nullopt;
        }
        // 終わりの詰め物は 0〜2 字（`=` が 3 字以上か、終わり以外にあれば誤り）
        std::size_t paddingCount = 0;
        while (paddingCount < text.size() && paddingCount < 3 && text[text.size() - 1 - paddingCount] == '=') {
            ++paddingCount;
        }
        if (paddingCount > 2) {
            return std::nullopt;
        }
        std::vector<std::uint8_t> bytes;
        bytes.reserve(text.size() / 4 * 3);
        for (std::size_t block = 0; block < text.size(); block += 4) {
            const bool isLastBlock = block + 4 == text.size();
            const std::size_t digitCount = isLastBlock ? 4 - paddingCount : 4;
            std::uint32_t bits = 0;
            for (std::size_t i = 0; i < 4; ++i) {
                std::uint8_t value = 0;
                if (i < digitCount) {
                    value = kDecodeTable[static_cast<unsigned char>(text[block + i])];
                    if (value == kInvalidDigit) {
                        return std::nullopt; // 表に無い字（`=` が途中にある、空白、URL 用の `-` と `_` など）
                    }
                }
                bits = (bits << 6) | value;
            }
            // 字が 2 つなら 1 バイト、3 つなら 2 バイト、4 つなら 3 バイト。詰め物の前の余りのビットは 0 でなければ誤り（同じバイトの書き方を 1 つにする）
            if (digitCount == 2 && (bits & 0xFFFFu) != 0) {
                return std::nullopt;
            }
            if (digitCount == 3 && (bits & 0xFFu) != 0) {
                return std::nullopt;
            }
            bytes.push_back(static_cast<std::uint8_t>((bits >> 16) & 0xFFu));
            if (digitCount >= 3) {
                bytes.push_back(static_cast<std::uint8_t>((bits >> 8) & 0xFFu));
            }
            if (digitCount == 4) {
                bytes.push_back(static_cast<std::uint8_t>(bits & 0xFFu));
            }
        }
        return bytes;
    }
} // namespace Engine
