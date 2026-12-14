#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace Engine {
    /// @brief GameObject の ID（保存と、物を指す欄と、元に戻すに使う 64 ビットの番号。エンジン化の E2 ①）。
    /// @note  Scene::CreateObject が乱数で付ける（Scene が持つ乱数の列。コードで作った物にも付く）。ファイルから作った物は、ファイルの ID を入れ直す（Scene::TrySetObjectId）。
    ///        GameObjectHandle（フレームをまたいで覚える値。読み込むたびに変わる）と違い、保存して読み直しても同じ。値 0 は「無し」。
    ///        ファイルには 16 桁の 16 進の文字で書く（JSON の数は double なので、64 ビットが入らない）。
    class ObjectId final {
    public:
        /// @brief 無しの ID（値 0）。
        constexpr ObjectId() = default;

        /// @brief 値から作る（0 は無し）。
        constexpr explicit ObjectId(std::uint64_t value) : m_value(value) {}

        [[nodiscard]] constexpr std::uint64_t GetValue() const { return m_value; }

        /// @brief 無しでないか（値が 0 でない）。
        [[nodiscard]] constexpr bool IsValid() const { return m_value != 0; }

        [[nodiscard]] constexpr bool operator==(const ObjectId& rhs) const = default;

    private:
        std::uint64_t m_value = 0;
    };

    /// @brief ファイルに書く形（16 桁の 16 進の小文字。無しの ID は "0000000000000000"）。
    [[nodiscard]] std::string FormatObjectId(ObjectId id);

    /// @brief ファイルの形を読む（16 桁の 16 進。大文字も受ける）。
    /// @return 長さか字が違うか、値が 0 なら std::nullopt
    [[nodiscard]] std::optional<ObjectId> ParseObjectId(std::string_view text);
} // namespace Engine

/// @brief unordered_map の鍵に使う。
template <>
struct std::hash<Engine::ObjectId> {
    [[nodiscard]] std::size_t operator()(const Engine::ObjectId& id) const noexcept { return std::hash<std::uint64_t>{}(id.GetValue()); }
};
