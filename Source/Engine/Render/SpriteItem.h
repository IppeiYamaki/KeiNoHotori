#pragma once

#include <array>
#include <cstdint>

#include "Engine/Render/RenderItem.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Texture;

    /// @brief 画面の 2D の四角の描き方（SpritePass が、描き方が変わる続きの所でシェーダーを置き直す）。
    enum class SpriteShading : std::uint8_t {
        Texture,           ///< テクスチャ × 色（UiImage。標準の Sprite シェーダー）
        DistanceFieldText, ///< テクスチャの R を SDF として読む字（UiText。標準の SpriteText シェーダー。0.5 で字の縁、m_outlineEdge で縁取りの外の縁）
    };

    /// @brief 画面の 2D の四角 1 つの描画の要求（UI）。1 フレームだけ生きる値型。RenderQueue::SubmitSprite で積み、SpritePass が、ポストエフェクトの後の
    ///        出力に、深度を書かずに混ぜて描く（ブルーム、出口の色、ディザ、FXAA は掛からない）。
    /// @note  テクスチャは借用（積んだ Component が、そのフレームの Draw まで持っている前提。RenderItem の Mesh と Material と同じ）。
    struct SpriteItem {
        /// 画面の画素（Release はクライアント領域、Debug は Game の窓の絵（出力）の左上が原点。x は右、y は下。Input::GetMousePosition と同じ）での、絵の左上・右上・左下・右下の角
        /// （回した四角でも、絵の同じ角の順）
        std::array<Vector2, 4> m_corners;
        /// 絵の左上の角の UV（x, y）と右下の角の UV（z, w）。FW の UV の決まり（テクスチャの左上が (0, 0)、v は下向き）。z < x や w < y なら裏返して読む
        Vector4 m_uvRect = { 0.0f, 0.0f, 1.0f, 1.0f };
        /// テクスチャに掛ける RGBA（乗算済みでないアルファ。字では字の色）。A が 0 以下（と NaN）で、効く縁取りも無い要求は、RenderQueue::SubmitSprite が積まない
        Vector4 m_color = { 1.0f, 1.0f, 1.0f, 1.0f };
        const Texture* m_texture = nullptr; ///< 借用。nullptr なら、SpritePass が RenderSystem の 1×1 の白を置く（色だけの四角）
        RenderLayer m_layer = RenderLayer::Default;
        std::uint16_t m_orderInLayer = 0;
        std::uint8_t m_hierarchyDepth = 0; ///< UI の親の数（9e4b。255 で止める。同じ層と層の中の順なら、親の後に子を描く）
        SpriteShading m_shading = SpriteShading::Texture;
        /// 縁取りの色（DistanceFieldText だけが使う。乗算済みでないアルファ。A が 0 なら縁取りなし）
        Vector4 m_outlineColor = { 0.0f, 0.0f, 0.0f, 0.0f };
        /// 縁取りの外の縁の SDF の値（DistanceFieldText だけが使う。0.5 未満で、字の外に縁取りの輪ができる。0.5 以上なら縁取りなし）
        float m_outlineEdge = 0.5f;
        /// 上に重ねる字の色の A（DistanceFieldText の、縁取りだけを先に描く回で使う。輪の A を、後で字を上に重ねた結果が 1 回で描く式と同じになるように
        /// 補う。字の中を描く回と、縁取りの無い字では 0）
        float m_overlayFillAlpha = 0.0f;
        /// 並べ替えのキー（RenderQueue::Sort が作る。上位から 層 → 層の中の順 → UI の親の数。同じキーは積んだ順のまま）
        std::uint64_t m_sortKey = 0;
    };
} // namespace Engine
