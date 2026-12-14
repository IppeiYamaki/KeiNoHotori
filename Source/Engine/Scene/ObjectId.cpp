#include "Engine/Scene/ObjectId.h"

#include <format>

namespace Engine {
    namespace {
        /// @brief ID の文字の長さ（64 ビットの 16 進）。
        constexpr std::size_t kObjectIdTextLength = 16;

        /// @brief 16 進の 1 字の値（16 進でなければ std::nullopt）。
        [[nodiscard]] std::optional<std::uint64_t> ToHexDigit(char c) {
            if (c >= '0' && c <= '9') {
                return static_cast<std::uint64_t>(c - '0');
            }
            if (c >= 'a' && c <= 'f') {
                return static_cast<std::uint64_t>(c - 'a' + 10);
            }
            if (c >= 'A' && c <= 'F') {
                return static_cast<std::uint64_t>(c - 'A' + 10);
            }
            return std::nullopt;
        }
    } // namespace

    std::string FormatObjectId(ObjectId id) { return std::format("{:016x}", id.GetValue()); }

    std::optional<ObjectId> ParseObjectId(std::string_view text) {
        if (text.size() != kObjectIdTextLength) {
            return std::nullopt;
        }
        std::uint64_t value = 0;
        for (const char c : text) {
            const std::optional<std::uint64_t> digit = ToHexDigit(c);
            if (!digit) {
                return std::nullopt;
            }
            value = (value << 4) | *digit;
        }
        if (value == 0) {
            return std::nullopt;
        }
        return ObjectId(value);
    }
} // namespace Engine
