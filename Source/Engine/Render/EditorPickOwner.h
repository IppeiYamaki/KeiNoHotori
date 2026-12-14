#pragma once

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstdint>

namespace Engine {
    /// @brief 描く要求の持ち主（GameObject）を、Render が Scene を知らずに運ぶための値（Debug の Scene の窓のクリックで選ぶ口。レーン E）。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。中身は GameObjectHandle の 3 つの語（Scene の番号、置き場所の番号、使い回した回数）で、
    ///        Render は比べて運ぶだけ（意味を読まない）。作るのと戻すのは GameObjectHandle::ToEditorPickOwner / FromEditorPickOwner。
    ///        既定の値（全部 0）は「持ち主なし」で、番号の的に描かない（選べない。粒や UI のように、持ち主を入れない要求）。
    struct EditorPickOwner {
        std::array<std::uint32_t, 3> m_words{}; ///< GameObjectHandle の中身（Scene の番号が 0 なら持ち主なし）

        /// @brief 持ち主があるか（Scene の番号が 0 でない）。
        [[nodiscard]] constexpr bool HasOwner() const { return m_words[0] != 0; }

        [[nodiscard]] constexpr bool operator==(const EditorPickOwner& rhs) const = default;
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
