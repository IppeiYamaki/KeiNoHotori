#pragma once

#if ENGINE_DEBUG_TOOLS

#include <optional>

#include "Engine/Utility/Math/Vector2.h"

namespace Engine {
    /// @brief SceneViewClick に渡す、1 フレームの左ボタンと周りの様子。
    struct SceneViewClickInput {
        bool m_isPressed = false;      ///< このフレームに左を押した
        bool m_isReleased = false;     ///< このフレームに左を離した
        Vector2 m_mousePosition;       ///< マウスの位置（ImGui の座標）
        bool m_canStart = false;       ///< 押したときに、クリックの候補にしてよいか（絵の上で押した、ギズモを掴んでいない、Alt と右・中を押していない、手の道具でない）
        bool m_shouldCancel = false;   ///< 押している間に、候補をやめるか（ギズモが掴んだ、右か中を押した、窓が隠れた）
    };

    /// @brief Debug の Scene の窓で、左の「クリック」（押して、ほとんど動かさずに離した）を見分ける（レーン E。Unity と同じく、押したときでなく離したときに選ぶ）。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。押した位置から kMaxMovePixels より遠くへ動いたら、ドラッグとしてやめる（見回しや平行移動と取り合わない）。
    ///        SceneViewPanel が持ち、入力の段で毎フレーム Update を呼ぶ。
    class SceneViewClick final {
    public:
        /// @brief 押した位置から、クリックとみなす動きの上限（画素。これより遠くへ動けばドラッグ）。
        static constexpr float kMaxMovePixels = 4.0f;

        /// @brief 1 フレームの入力で進める。
        /// @return このフレームでクリックが決まったら、押した位置（ImGui の座標）。決まらなければ std::nullopt
        [[nodiscard]] std::optional<Vector2> Update(const SceneViewClickInput& input);

        /// @brief 候補をやめる（窓を閉じた、絵を出さなかったなど）。
        void Cancel() { m_isPending = false; }

        /// @brief 押して、まだクリックかドラッグかが決まっていないか。
        [[nodiscard]] bool IsPending() const { return m_isPending; }

    private:
        Vector2 m_pressPosition; ///< 押した位置
        bool m_isPending = false;
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
