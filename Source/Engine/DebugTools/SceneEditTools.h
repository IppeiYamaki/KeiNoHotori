#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>

#include "Engine/DebugTools/TransformGizmo.h"

namespace Engine {
    /// @brief Debug の Scene の窓の道具（左の縦の帯。8c-2c）。
    enum class SceneEditTool : std::uint8_t {
        Hand,   ///< 手（Q）。Scene の窓の絵の上の左ドラッグで平行移動する。ギズモを出さない
        Move,   ///< 移動（W）
        Rotate, ///< 回転（E）
        Scale,  ///< 拡大（R）
    };

    /// @brief 道具がギズモの操作か（手でないか）。
    [[nodiscard]] constexpr bool IsGizmoTool(SceneEditTool tool) { return tool != SceneEditTool::Hand; }

    /// @brief ギズモの道具の操作（手は移動として返す。IsGizmoTool で先に見る）。
    [[nodiscard]] constexpr GizmoOperation ToGizmoOperation(SceneEditTool tool) {
        switch (tool) {
        case SceneEditTool::Rotate:
            return GizmoOperation::Rotate;
        case SceneEditTool::Scale:
            return GizmoOperation::Scale;
        default:
            return GizmoOperation::Move;
        }
    }

    /// @brief Debug の Scene の窓の道具の値（8c-2c。ENGINE_DEBUG_TOOLS のときだけある）。Application が値で持ち、SceneViewPanel（帯で書き、手の道具と
    ///        格子とデバッグの線を読む）と SceneDebugPanel（キーとインスペクターで書き、ギズモに写す）が借りる。保存しない（起動のたびに既定に戻る）。
    struct SceneEditTools {
        SceneEditTool m_tool = SceneEditTool::Move;         ///< 道具（キー Q / W / E / R。起動は移動）
        GizmoSpace m_space = GizmoSpace::World;             ///< 移動と回転の軸の向き（キー X。拡大はいつもローカル）
        GizmoPivotMode m_pivotMode = GizmoPivotMode::Pivot; ///< ギズモを置く所（物の原点か、物の中心か）
        GizmoSnapValues m_snap;                             ///< Ctrl の刻み（移動・回転・拡大）
        bool m_isGridVisible = true;                        ///< Scene の窓に格子を出すか
        bool m_areDebugLinesVisible = true;                 ///< Scene の窓にデバッグの線を出すか（Game の窓の「デバッグの線」とは別）
        bool m_hasUnsavedSceneEdits = false;                ///< 今の場面を Debug から変えたか（インスペクターの欄、ギズモ、プロジェクトの窓の「場面に置く」「選んだ物に付ける」。
                                                            ///< 場面はファイルに保存できないので、切り替えると消える。Application が、場面が替わったら下ろし、プロジェクトの窓が
                                                            ///< 切り替えの前に確かめる。9 の段のレーン J）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
