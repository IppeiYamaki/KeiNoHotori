#pragma once

#include <cstdint>

namespace Engine {
    /// @brief 色の表で塗り分ける番号の枠の数（RenderItem::m_debugColorKeys の 8 ビットの値の数。RenderSystem::RegisterDebugColorKey で名前を付ける）。
    inline constexpr std::uint32_t kDebugColorKeyCount = 4;
    /// @brief 色分けの番号の「塗り分けない」値（番号を入れていない描く要求。表示では灰色）。
    inline constexpr std::uint8_t kDebugColorKeyNone = 0xFF;
    /// @brief 「物ごと」の色分けの枠（RenderSystem が Initialize で登録する。MeshRenderer が、物ごとに違う番号を入れる）。
    inline constexpr std::uint32_t kObjectDebugColorKeySlot = 0;
    /// @brief 「LOD の段」の色分けの枠（RenderSystem が Initialize で登録する。LOD を選ぶ所が、選んだ段の番号（0 が一番細かい）を入れる。LodGroup の付いた
    ///        MeshRenderer（DOD-2a の ③）と、地形の塊（TerrainComponent。9e2n））。
    inline constexpr std::uint32_t kLodDebugColorKeySlot = 1;

    /// @brief 材質の値を色で見る表示と、光と色分けの表示（9e1b の ③。Game と Scene の窓の「表示」の一覧。Debug の確かめの道具）。視点ごとの値で、メインの視点は
    ///        RenderSystem::SetMaterialDebugView、Debug の編集用の視点は RenderView::m_materialDebugView で選び、その視点の FrameCB の g_materialDebugView に書く。
    ///        値は EngineAssets/Shaders/MaterialDebugView.hlsli の MATERIAL_DEBUG_VIEW_* と同じ。
    /// @note  2 つの種類がある（IsMaterialValueView）。
    ///        - 値を出す表示（Normal〜Emissive、Shadow、WorldPosition、PunctualLightCount）: 標準の Lit・Pbr・Toon・MToon のピクセルシェーダー（と、ShadeLitPixelPS か ShadePbrPixelPS を呼ぶ
    ///          Game のシェーダー）が、光の代わりに値を色で出す。その視点は、ポストエフェクトと遮蔽（AO）を掛けない合成（露出 1、出口の曲線なしで sRGB に直すだけ）を
    ///          通すので、画面の値が材質の値になる（法線は × 0.5 + 0.5、粗さ・金属・遮蔽・影は灰色の値。基本色と発光は見た目の色）。PBR でない材質（Lit と Toon）は、
    ///          法線・基本色・影・位置だけを出し、粗さ・金属・遮蔽・発光は黒にする。PunctualLightCount は、光の式を通した後に、その画素が回した光の数の色に
    ///          差し替える（値が、光のループの後でしか分からないため。光を当てない印の Material でも出す）。
    ///        - 光を残す表示（LightingOnly、ShadowCascades、DebugColorKey0〜3、Meshlet）: いつもの光とポストエフェクトのまま、色だけを変える。
    ///        空、粒、輪郭線、UI、字、デバッグの線と、標準の Unlit のシェーダーの物は、表示によらず今のまま。
    ///        画面の値が材質の値どおりになるのは、不透明な物の内側の画素（混ぜて描く Material は後ろと線形の値で混ざり、MSAA の縁の画素は線形で平均してから
    ///        sRGB に直すので、2 つの値の平均にならない）。
    enum class MaterialDebugView : std::uint32_t {
        None = 0,     ///< 通常（光を当てる。既定）
        Normal,       ///< 法線（法線マップを当てた後のワールドの向き × 0.5 + 0.5。Pbr の裏の面は、裏返した向き）
        VertexNormal, ///< 頂点の法線（法線マップの前。× 0.5 + 0.5。Pbr の裏の面は、裏返した向き。Lit と Toon は、どちらの表示でも裏返さない）
        BaseColor,    ///< 基本色（テクスチャ × 基本色。光を当てない）
        Roughness,    ///< 粗さ（テクスチャ × Material の値。シェーダーの下限で収める前。灰色）
        Metallic,     ///< 金属（灰色）
        Occlusion,    ///< 遮蔽（1 + 強さ ×（テクスチャの R − 1）。灰色）
        Emissive,     ///< 発光（発光の色 × テクスチャ × 発光の強さ）
        LightingOnly,   ///< 光だけ（基本色を灰色 0.5、発光を 0 にして、いつもの光とポストエフェクトを当てる）
        Shadow,         ///< 影だけ（平行光源の影の値。1 が日向、0 が影。灰色）
        WorldPosition,  ///< 位置（ワールドの位置の 1 m ごとの端数を R・G・B に。x が R、y が G、z が B）
        ShadowCascades, ///< 影の段の色分け（段ごとの色をいつもの絵に掛ける。0 赤、1 緑、2 青、3 黄。LightComponent の印と同じ色）
        DebugColorKey0, ///< 色分けの枠 0（RenderItem::m_debugColorKeys の番号を色の表で、いつもの絵に掛ける。枠 0 は RenderSystem が登録する「物ごと」）
        DebugColorKey1, ///< 色分けの枠 1（RenderSystem が登録する「LOD の段」）
        DebugColorKey2, ///< 色分けの枠 2
        DebugColorKey3, ///< 色分けの枠 3
        /// 光の数（点光源とスポット。その画素が回した光の数を色で出す。黒 0、青 1、緑 4、黄 8、橙 16、赤 32 以上。光の箱の列の長さで、箱を使わない視点は、
        /// 見えている光の数（画面の全体が 1 色）。値を出す表示。9e5a。色は MaterialDebugView.hlsli の ShadePunctualLightCountViewPS）
        PunctualLightCount,
        Wetness, ///< 濡れ（物の表の濡れ。Wetness の Component の値。0 が黒、1 が白の灰色。値を出す表示。濡れの仕組みの wt0）
        /// 塊の色分け（DOD-2 の ⑫a。光を残す表示。メッシュシェーダーの道の物は塊（メッシュレット）ごとに、色の表の 8 色をいつもの絵に掛ける。ModelMS が、表示が「塊」の視点だけ、頂点の欄
        /// DebugLodKey の上の 24 ビットに塊の番号を入れ、標準の Lit・Toon・Pbr・MToon・Terrain の画素のシェーダーが読む（出す量は増えない）。頂点シェーダーの道の物と
        /// ほかの物は暗めの灰色なので、どちらの道で描いているかも分かる）
        Meshlet,
        Count,
    };
    static_assert(static_cast<std::uint32_t>(MaterialDebugView::PunctualLightCount) - static_cast<std::uint32_t>(MaterialDebugView::DebugColorKey0) == kDebugColorKeyCount);

    /// @brief 値を出す表示か（ポストエフェクトと遮蔽（AO）を外す表示。通常と光を残す表示は false）。
    [[nodiscard]] constexpr bool IsMaterialValueView(MaterialDebugView view) {
        return (view != MaterialDebugView::None && view != MaterialDebugView::LightingOnly && view != MaterialDebugView::ShadowCascades && view < MaterialDebugView::DebugColorKey0) ||
            view == MaterialDebugView::PunctualLightCount || view == MaterialDebugView::Wetness;
    }

    /// @brief 色分けの枠 slot（0〜kDebugColorKeyCount − 1）の表示。
    [[nodiscard]] constexpr MaterialDebugView GetDebugColorKeyView(std::uint32_t slot) {
        return static_cast<MaterialDebugView>(static_cast<std::uint32_t>(MaterialDebugView::DebugColorKey0) + slot);
    }
} // namespace Engine
