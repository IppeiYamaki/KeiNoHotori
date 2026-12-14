#pragma once

#include <cstdint>

#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Texture;

    /// @brief 3D 空間の字の大きさの決め方（WorldText の値。WorldTextPass が視点ごとに、字の単位を画面の画素にする倍率を決める）。
    enum class WorldTextSizeMode : std::uint8_t {
        ScreenConstant, ///< 画面で一定（単位は基準の解像度の画素。近くても遠くても、画面で同じ大きさ。案内の字）
        World,          ///< 世界の大きさ（単位は m。遠いと小さくなる。看板）
    };

    /// @brief 3D 空間の字の、四角 1 枚（字 1 つの縁取りか中か、地の板）。WorldTextItem が、RenderQueue の字の四角の列の続きとして持つ。
    struct WorldTextGlyph {
        /// 四角の左・上・右・下（点からのずれ。字の単位（WorldTextItem::m_sizeMode）で、x は右、y は下。画面に平行な面の上）
        Vector4 m_rect = { 0.0f, 0.0f, 0.0f, 0.0f };
        /// 絵の左上の角の UV（x, y）と右下の角の UV（z, w）。地の板では使わない
        Vector4 m_uvRect = { 0.0f, 0.0f, 1.0f, 1.0f };
        /// 字の色か板の色（乗算済みでないアルファ）
        Vector4 m_color = { 1.0f, 1.0f, 1.0f, 1.0f };
        /// 縁取りの色（字だけが使う。A が 0 なら縁取りなし）
        Vector4 m_outlineColor = { 0.0f, 0.0f, 0.0f, 0.0f };
        /// 字のアトラスのページ（借用。nullptr なら地の板（色だけの四角））
        const Texture* m_texture = nullptr;
        /// 縁取りの外の縁の SDF の値（SpriteItem::m_outlineEdge と同じ）
        float m_outlineEdge = 0.5f;
        /// 上に重ねる字の色の A（SpriteItem::m_overlayFillAlpha と同じ）
        float m_overlayFillAlpha = 0.0f;
    };

    /// @brief 3D 空間の 1 点に出す字 1 塊の描画の要求（WorldText）。1 フレームだけ生きる値型。RenderQueue::SubmitWorldText で四角の列と一緒に積み、
    ///        WorldTextPass が視点ごとに、点を画面へ写し、四角をカメラに正面を向けて（画面に平行に）、ポストエフェクトの後の出力へ描く。
    /// @note  四角のテクスチャは借用（積んだ Component の Font が、そのフレームの Draw まで持っている前提。SpriteItem と同じ）。
    struct WorldTextItem {
        Vector3 m_anchor; ///< 字の塊の点（ワールドの位置）
        WorldTextSizeMode m_sizeMode = WorldTextSizeMode::ScreenConstant;
        float m_screenScale = 1.0f;       ///< 画面で一定のとき、字の単位（基準の解像度の画素）1 つが画面の何画素か（UI の倍率。0 より大きい）
        float m_depthBias = 0.0f;         ///< 物の陰を比べる深さを、カメラの方へ寄せる量（m。0 以上）
        bool m_isOccluded = true;         ///< 場面の物の陰に隠れるか（false なら、いつも上に描く）
        float m_fadeStartDistance = 0.0f; ///< 遠さで消す始まりの距離（m。ここまでは A を掛けない）
        float m_fadeEndDistance = 0.0f;   ///< 遠さで消す終わりの距離（m。ここで A が 0。0 以下なら遠さで消さない）
        std::uint32_t m_firstGlyph = 0;   ///< 四角の列の中の頭（RenderQueue::SubmitWorldText が置く）
        std::uint32_t m_glyphCount = 0;   ///< 四角の数（RenderQueue::SubmitWorldText が置く。描く順: 板 → 縁取り → 字の中）
    };
} // namespace Engine
