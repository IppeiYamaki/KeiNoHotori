#include "Engine/DebugTools/SceneViewClick.h"

#if ENGINE_DEBUG_TOOLS

namespace Engine {
    std::optional<Vector2> SceneViewClick::Update(const SceneViewClickInput& input) {
        if (input.m_isPressed) {
            // 押したフレーム: 候補にしてよいときだけ、押した位置を覚える（前の候補は捨てる）。押して同じフレームに離した物は、ここでは決めない
            // （ImGui は押しと離しを別のフレームに分けて渡す）
            m_isPending = input.m_canStart;
            m_pressPosition = input.m_mousePosition;
            return std::nullopt;
        }
        if (!m_isPending) {
            return std::nullopt;
        }
        // 押している間: ギズモが掴んだ・右か中を押した・遠くへ動いた（ドラッグ）なら、やめる
        const Vector2 move = input.m_mousePosition - m_pressPosition;
        if (input.m_shouldCancel || move.LengthSquared() > kMaxMovePixels * kMaxMovePixels) {
            m_isPending = false;
            return std::nullopt;
        }
        if (input.m_isReleased) {
            m_isPending = false;
            return m_pressPosition;
        }
        return std::nullopt;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
