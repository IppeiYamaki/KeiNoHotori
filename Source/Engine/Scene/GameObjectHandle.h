#pragma once

#include <cstdint>

#if ENGINE_DEBUG_TOOLS
#include "Engine/Render/EditorPickOwner.h"
#endif

namespace Engine {
    /// @brief フレームをまたいで GameObject を覚えるための値（ENG-OBJ-002）。Scene::Resolve で GameObject* に戻す。
    /// @note  Scene の中の置き場所の番号（index）と、その置き場所を使い回した回数（generation）と、Scene の番号の組。
    ///        GameObject が破棄されると generation が進むので、古い Handle は Resolve で nullptr になる。
    ///        Scene の番号は読み込むたびに変わるので、前の Scene の Handle も nullptr になる。
    ///        生ポインタで持ってよいのは、1 フレームの中の一時的な参照だけ。
    class GameObjectHandle final {
    public:
        /// @brief どの GameObject も指さない Handle。
        constexpr GameObjectHandle() = default;

        [[nodiscard]] constexpr bool operator==(const GameObjectHandle& rhs) const = default;

        /// @brief 描く要求の「変わらない鍵」にする（遮蔽のカリングの履歴の鍵。DOD-2 の ⑧'。Render は Scene を知らないので数にして渡す）。
        /// @return どの GameObject も指さない Handle は 0。ほかは 0 でない値（違う GameObject が同じ値になることはまれにあるが、遮蔽の履歴が外れて
        ///         手間が少し増えるだけで、絵は変わらない）
        [[nodiscard]] constexpr std::uint64_t ToRenderKey() const {
            if (m_sceneId == 0) {
                return 0;
            }
            const std::uint64_t key = (static_cast<std::uint64_t>(m_index) << 32u) ^ (static_cast<std::uint64_t>(m_generation) * 0x9E3779B97F4A7C15ull) ^ m_sceneId;
            return key != 0 ? key : 1;
        }

#if ENGINE_DEBUG_TOOLS
        /// @brief 描く要求に付ける持ち主の値にする（Debug の Scene の窓のクリックで選ぶ口。Render は Scene を知らないので、中身の 3 つの語をそのまま運ぶ。レーン E）。
        /// @note  どの GameObject も指さない Handle は、持ち主なし（EditorPickOwner::HasOwner が false）になる。
        [[nodiscard]] constexpr EditorPickOwner ToEditorPickOwner() const { return EditorPickOwner{ { m_sceneId, m_index, m_generation } }; }

        /// @brief ToEditorPickOwner の値から Handle に戻す（指す GameObject は、いつもの Handle と同じく Scene::Resolve で確かめる。消えた物と別の Scene の物は nullptr）。
        [[nodiscard]] static constexpr GameObjectHandle FromEditorPickOwner(const EditorPickOwner& owner) {
            return owner.HasOwner() ? GameObjectHandle(owner.m_words[0], owner.m_words[1], owner.m_words[2]) : GameObjectHandle();
        }
#endif

    private:
        friend class Scene;

        static constexpr std::uint32_t kInvalidIndex = UINT32_MAX;

        constexpr GameObjectHandle(std::uint32_t sceneId, std::uint32_t index, std::uint32_t generation)
            : m_sceneId(sceneId), m_index(index), m_generation(generation) {}

        std::uint32_t m_sceneId = 0; ///< 0 はどの Scene でもない
        std::uint32_t m_index = kInvalidIndex;
        std::uint32_t m_generation = 0;
    };
} // namespace Engine
