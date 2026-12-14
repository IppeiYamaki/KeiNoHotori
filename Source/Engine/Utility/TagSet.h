#pragma once

#include <cstdint>
#include <type_traits>

#include "Engine/Utility/Assert.h"

namespace Engine {
    /// @brief タグの集合（64 個までの固定長のビット集合）。
    /// @note  タグの種類は Game 側が enum で決める（例: enum class Tag : std::uint8_t { Player, Enemy };）。
    ///        列挙子の値をビットの位置に使うので、値は 0 から kMaxTagCount - 1 までにする。
    ///        文字列からタグの番号を引く登録簿は作らない（その登録簿の持ち主が要り、static にもできないため。FW12-ARC-006）。
    class TagSet final {
    public:
        /// @brief 持てるタグの数。
        static constexpr std::uint32_t kMaxTagCount = 64;

        /// @brief タグを足す。
        template <class TTag>
            requires std::is_enum_v<TTag>
        void Add(TTag tag) {
            m_bits |= ToBit(tag);
        }

        /// @brief タグを取り除く。
        template <class TTag>
            requires std::is_enum_v<TTag>
        void Remove(TTag tag) {
            m_bits &= ~ToBit(tag);
        }

        /// @brief タグを持っているか。
        template <class TTag>
            requires std::is_enum_v<TTag>
        [[nodiscard]] bool Has(TTag tag) const {
            return (m_bits & ToBit(tag)) != 0;
        }

        /// @brief すべてのタグを取り除く。
        void Clear() { m_bits = 0; }

        /// @brief タグを 1 つも持っていないか。
        [[nodiscard]] bool IsEmpty() const { return m_bits == 0; }

    private:
        template <class TTag>
        [[nodiscard]] static std::uint64_t ToBit(TTag tag) {
            const auto index = static_cast<std::uint64_t>(tag);
            ENGINE_ASSERT(index < kMaxTagCount, "Tag value must be less than TagSet::kMaxTagCount.");
            return index < kMaxTagCount ? (std::uint64_t{ 1 } << index) : 0;
        }

        std::uint64_t m_bits = 0;
    };
} // namespace Engine
