#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <vector>

#include "Engine/Render/DebugDraw.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief Debug の Scene の窓の格子（XZ の面、y = 0。8c-2c）の形と色。BuildEditorGridLines が使い、Tests12 が確かめる。
    struct EditorGridStyle final {
        static constexpr int kHalfLineCount = 20;                                                         ///< 中心から片側の線の本数（1 m おきに、中心から ±20 m）
        static constexpr int kMajorInterval = 10;                                                         ///< 明るい線の間隔（m。ワールドの値がこの倍数の線。中心もこの倍数へ丸める）
        static constexpr std::size_t kLineCount = 2 * (2 * static_cast<std::size_t>(kHalfLineCount) + 1); ///< 線の本数（x に沿う線と z に沿う線が 41 本ずつ）
        static constexpr float kMaxCenter = 1.0e6f;                                                       ///< 中心の x と z の大きさの上限（m。float が 1 m の刻みを保つ範囲）
        static constexpr Vector4 kMinorColor{ 0.35f, 0.35f, 0.35f, 1.0f };                                ///< 1 m おきの線（暗い灰）
        static constexpr Vector4 kMajorColor{ 0.55f, 0.55f, 0.55f, 1.0f };                                ///< 10 m おきの線（少し明るい灰）
        static constexpr Vector4 kXAxisColor{ 0.75f, 0.30f, 0.30f, 1.0f };                                ///< x 軸（z = 0 の、x に沿う線。赤み）
        static constexpr Vector4 kZAxisColor{ 0.30f, 0.45f, 0.80f, 1.0f };                                ///< z 軸（x = 0 の、z に沿う線。青み）
    };

    /// @brief Debug の Scene の窓の格子の線を作る（8c-2c。値の関数。D3D12 も ImGui も使わない）。
    /// @param focus 格子を寄せる点（編集用のカメラの注視点。y は見ない）。中心は、x と z を明るい線の間隔（10 m）の倍数へ丸めた所（有限でない成分は 0、
    ///              ±EditorGridStyle::kMaxCenter の外の成分は、そこで止めてから丸める）
    /// @param lines 線を入れる先（空にしてから EditorGridStyle::kLineCount 本を入れる。容量は残すので、毎フレーム同じ列に呼んでも確保が起きない）
    /// @note  線は y = 0 の面の、中心から ±20 m の正方形の中だけ。z が一定で x に沿う線と、x が一定で z に沿う線が、1 m おきに 41 本ずつ。色は、暗い灰（1 m おき）、
    ///        明るい灰（ワールドの値が 10 の倍数）、x 軸の線（z = 0）は赤み、z 軸の線（x = 0）は青み（軸が正方形に入るときだけ）。交わる所で明るい線が上に出るように、
    ///        暗い灰 → 明るい灰 → 軸の線の順に入れる（EditorLinePass は深度を書かないので、同じ所では後に描いた線が残る）。
    void BuildEditorGridLines(const Vector3& focus, std::vector<DebugLine>& lines);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
