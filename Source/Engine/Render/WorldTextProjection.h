#pragma once

#include <optional>

#include "Engine/Render/WorldTextItem.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 3D 空間の字の塊を、1 つの視点の画面へ写した結果（TryProjectWorldText）。
    struct WorldTextProjection final {
        Vector2 m_screenAnchor;       ///< 点を写した画面の点（画素。左上が原点、y は下向き。画面の外のこともある）
        float m_pixelsPerUnit = 0.0f; ///< 字の単位 1 つが画面の何画素か（画面で一定なら UI の倍率、世界の大きさなら点の深さでの 1 m の画素）
        float m_depth = 0.0f;         ///< 物の陰を比べる深度（NDC の z。深度のずらしをカメラの方へ掛けた点。0〜1 に収める）
        float m_viewDepth = 0.0f;     ///< 点のクリップの w（透視投影ではビューの空間の z。遠い順に並べるのに使う）
        float m_fadeAlpha = 1.0f;     ///< 遠さで消す倍率（0 より大きく 1 以下。0 になる塊は std::nullopt）
    };

    /// @brief 遠さで消す倍率（距離が始まり以下で 1、終わり以上で 0、間は線形）。
    /// @param distance      カメラから点までの距離（m）
    /// @param startDistance 始まりの距離（m）
    /// @param endDistance   終わりの距離（m。0 以下なら遠さで消さず、いつも 1。始まり以下なら、終わり以上で 0、手前で 1 の段にする）
    [[nodiscard]] float ComputeWorldTextFadeAlpha(float distance, float startDistance, float endDistance);

    /// @brief 字の塊を、1 つの視点の画面へ写す（WorldTextPass が視点ごとに呼ぶ。D3D12 に触れない）。
    /// @param item           字の塊（点、大きさの決め方、UI の倍率、深度のずらし、遠さで消す距離を読む。四角の列は読まない）
    /// @param view           ビューの行列（RenderView::m_view）
    /// @param projection     射影の行列（RenderView::m_projection。左手系で深度 0〜1、近いほど小さい）
    /// @param cameraPosition カメラの位置（RenderView::m_position。遠さで消す距離を測る）
    /// @param outputSize     出力の大きさ（画素）
    /// @return 写した結果。点がカメラの面かその後ろ、出力の大きさや値が使えない、遠さで消す倍率が 0 のときは std::nullopt（描かない）
    /// @note  四角は画面に平行な面に置くので、四角の中の深度はどこも m_depth と同じ。世界の大きさの倍率は、射影の (1,1) と点のクリップの w から出す
    ///        （透視投影でも平行投影でも同じ式。画面に平行なので、横と縦の倍率は同じ）。
    [[nodiscard]] std::optional<WorldTextProjection> TryProjectWorldText(const WorldTextItem& item, const Matrix& view, const Matrix& projection, const Vector3& cameraPosition,
        const Vector2& outputSize);
} // namespace Engine
