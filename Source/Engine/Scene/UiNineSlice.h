#pragma once

#include <array>
#include <cstddef>

#include "Engine/Scene/UiLayout.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief UiImage の 9 スライス（9e4b）。テクスチャの UV の四角を枠の幅で 3 × 3 に分け、角は伸ばさず、辺と真ん中を伸ばして描く（Unity の Image の Sliced と同じ考え方）。
    /// @note  枠の幅はテクスチャの画素（左・上・右・下は、絵の左・上・右・下）。どれかの幅が 0 より大きいと 9 スライスになる（IsUiNineSliceEnabled）。
    ///        四角が枠より小さい軸は、両側の枠を同じ割合で縮める。辺を並べる形（タイル）は無い。
    struct UiNineSlice {
        float m_left = 0.0f;            ///< 左の枠の幅（テクスチャの画素。有限で 0 以上）
        float m_top = 0.0f;             ///< 上の枠の幅（テクスチャの画素。有限で 0 以上）
        float m_right = 0.0f;           ///< 右の枠の幅（テクスチャの画素。有限で 0 以上）
        float m_bottom = 0.0f;          ///< 下の枠の幅（テクスチャの画素。有限で 0 以上）
        float m_borderScale = 1.0f;     ///< 枠の倍率（有限で 0 より大きい。1 なら、テクスチャの 1 画素が基準の解像度の 1 画素）
        bool m_shouldDrawCenter = true; ///< 真ん中を描くか（false なら枠だけ）
    };

    /// @brief 9 スライスの 1 枚。
    struct UiNineSlicePiece {
        std::array<Vector2, 4> m_corners; ///< 画面の画素の角（左上・右上・左下・右下。UiRectFrame と同じ順）
        Vector4 m_uvRect;                 ///< x, y が左上の角の UV、z, w が右下の角の UV（SpriteItem::m_uvRect と同じ形。裏返しなら右下が左上より手前）
    };

    /// @brief 使える値か（4 つの幅が有限で 0 以上、倍率が有限で 0 より大きい）。
    [[nodiscard]] bool IsValidUiNineSlice(const UiNineSlice& slice);

    /// @brief 9 スライスで描くか（使える値で、どれかの幅が 0 より大きい）。
    [[nodiscard]] bool IsUiNineSliceEnabled(const UiNineSlice& slice);

    /// @brief 四角 frame を、9 スライスの最大 9 枚に分ける（上の行の左から。大きさ 0 の物と、描かない真ん中は入れない）。
    /// @param frame       描く四角（TryBuildUiRectFrame か TryResolveUiFrame で作った物。角は MapUiRectPoint で写す）
    /// @param uvRect      UV の四角（UiImage::GetUvRect の形。x, y が絵の左上の角の UV、z, w が幅と高さ。負なら、その向きに裏返す）
    /// @param textureSize テクスチャの画素の大きさ（各成分が有限で 0 より大きい）
    /// @param slice       枠の幅と倍率（IsValidUiNineSlice）
    /// @param outPieces   作った物（返した枚数の分だけ書く）
    /// @return 書いた枚数（0〜9。値が使えなければ 0）
    /// @note  裏返しの軸は、画面の手前の側に絵の向こうの側の枠が来る（絵ごと裏返す）。UV の四角が枠より小さい軸は、UV の枠も同じ割合で縮める。
    [[nodiscard]] std::size_t BuildUiNineSlicePieces(const UiRectFrame& frame, const Vector4& uvRect, const Vector2& textureSize, const UiNineSlice& slice,
        std::array<UiNineSlicePiece, 9>& outPieces);
} // namespace Engine
