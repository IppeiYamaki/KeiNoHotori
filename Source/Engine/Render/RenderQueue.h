#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Render/ParticleItem.h"
#include "Engine/Render/RenderItem.h"
#include "Engine/Render/SpriteItem.h"
#include "Engine/Render/FireVolumeItem.h"
#include "Engine/Render/WetnessFlowItem.h"
#include "Engine/Render/VegetationItem.h"
#include "Engine/Render/WaterItem.h"
#include "Engine/Render/WaterfallItem.h"
#include "Engine/Render/WorldTextItem.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class TerrainSurfaceMaps;

    /// @brief Scene 層から描画の要求を受け取る唯一の入口。RenderItem は不透明と透明の 2 つの列に分けて積み、粒（ParticleItem）は 3 つ目の列に、
    ///        画面の 2D の四角（SpriteItem）は 4 つ目の列に、草木の型（VegetationItem。9e2n）は 5 つ目の列に積む。
    ///        地形の表面の絵（TerrainSurfaceMaps。9e2n）は、描く物でなく「このフレームに GPU へ写す物」として、6 つ目の列に積む。
    /// @note  描画しない。Scene を知らない。
    class RenderQueue final {
    public:
        /// @brief 描画の要求を積む（CPP-VOC-006 の Submit）。
        /// @note  基本色のアルファが 0 以下の Material（Material::IsFullyTransparent）の要求は積まない（描かない）。
        ///        Material::ShouldBlend（AlphaMode::Blend か、A が 1 未満）なら透明の列、ほかは不透明の列に積む（毎フレーム決める）。
        ///        不透明の列の並べ替えのキーは、ここで作る（透明の列のキーは、カメラの位置が分かる Sort で作る）。
        void Submit(const RenderItem& item);

        /// @brief 粒の描画の要求を積む（CPP-VOC-006 の Submit）。粒が 0 個の要求は積まない。
        /// @note  並べ替えのキーは、透明の列と同じく Sort で作る。
        void SubmitParticles(const ParticleItem& item);

        /// @brief 画面の 2D の四角の描画の要求を積む（CPP-VOC-006 の Submit）。色の A が 0 以下（と NaN）で、効く縁取り（描き方が DistanceFieldText で、縁取りの色の A が 0 より大きく、縁の値が 0.5 未満）も無い要求は積まない（見えないので描かない）。
        /// @note  並べ替えのキーは Sort で作る。
        void SubmitSprite(const SpriteItem& item);

        /// @brief 3D 空間の字の塊の描画の要求を、その四角（板 → 縁取り → 字の中の順）と一緒に積む（CPP-VOC-006 の Submit。WorldText）。
        ///        四角は字の四角の列の末尾に写し、要求の m_firstGlyph と m_glyphCount を置き直してから積む。四角が 0 枚の要求は積まない。
        /// @note  並べ替えない（WorldTextPass が視点ごとに、カメラから遠い順に並べて描く）。
        void SubmitWorldText(const WorldTextItem& item, std::span<const WorldTextGlyph> glyphs);

        /// @brief 草木の型の描画の要求を積む（CPP-VOC-006 の Submit。9e2n）。1 本も無い要求（m_instanceCount が 0）と、基本色のアルファが 0 以下の
        ///        Material の要求は積まない。
        /// @note  並べ替えない（積んだ順に、VegetationPass がカリングして描く。深度を比べて書くので、絵は順に依らない）。
        void SubmitVegetation(const VegetationItem& item);

        /// @brief 体積の火の要求を積む（FireVolumePass が計算して描く）。
        void SubmitFireVolume(const FireVolumeItem& item) { m_fireVolumeItems.push_back(item); }

        /// @brief 水面の要求を積む（WaterPass が描く。9e2w の c②）。
        void SubmitWater(const WaterItem& item) { m_waterItems.push_back(item); }

        /// @brief 滝の要求を積む（WaterPass が幕と滝つぼの泡を描き、WaterfallParticlePass がしぶきと霧を生む。9e2w の c⑤）。
        void SubmitWaterfall(const WaterfallItem& item) { m_waterfallItems.push_back(item); }

        /// @brief 頂点の水と流れを進める要求を積む（WetnessFlowPass が計算する。濡れの仕組みの wt2）。
        void SubmitWetnessFlow(const WetnessFlowItem& item) { m_wetnessFlowItems.push_back(item); }

        /// @brief 地形の表面の絵（層の重みと重ね表示）を、このフレームに GPU へ写す物として積む（9e2n）。まだ写していない所のある絵だけを、TerrainComponent が積む。
        /// @note  描く物ではない（地形の塊は RenderItem として積む）。RenderSystem::Draw が、前の束（影の束と場面の束の前）で TerrainSurfaceMaps::Upload を呼ぶ。
        ///        同じ絵を 2 回積んでも、写すのは 1 回（2 回目は、変わった四角が無い）。
        void SubmitTerrainSurfaceMaps(TerrainSurfaceMaps& maps) { m_terrainSurfaceMaps.push_back(&maps); }

        /// @brief 不透明の列は 層 → Material → Mesh → サブメッシュ → 層の中の順、透明の列は 層 → カメラから遠い順 → 層の中の順で並べ替える。
        ///        どちらも同じキーは積んだ順のまま（透明の列では、1 つの物のサブメッシュは同じ距離なので、サブメッシュの番号の順のまま）。
        ///        不透明の列の Mesh とサブメッシュの順は、同じ Material の同じ Mesh のサブメッシュの要求を続けて並べ、描く部品が 1 回の描画にまとめるため
        ///        （自動のインスタンス化。DOD-2a の ②。Material と Mesh は、作った順の番号の下位のビットで並べる）。
        ///        粒の列は、透明の列と同じ形（層 → カメラから遠い順 → 層の中の順。距離は ParticleItem::m_origin まで）で並べる。
        ///        画面の 2D の四角の列は、層 → 層の中の順で並べる（カメラからの距離は使わない。同じキーは積んだ順のまま）。
        /// @param cameraPosition 透明の要求と粒の要求の距離を測るカメラの位置（距離は、要求のワールド行列の位置か m_origin までの長さ）
        void Sort(const Vector3& cameraPosition);

        /// @brief 不透明の列と透明の列の要求に、物の表の番号（RenderItem::m_objectIndex）を置く（不透明の列の順に 0 から、続けて透明の列の順。DOD-1 の ③）。
        ///        草木の要求（VegetationItem::m_objectIndex。9e2n）にも、その後ろに続く番号を置く（物の行列と影を受ける印を、同じ表から読む）。
        /// @return 番号を置いた要求の数（物の表の大きさ）
        /// @note  RenderSystem::Draw が、最初の並べ替えの後に 1 回呼ぶ（番号は要求が持つので、後で並べ直しても表と合う）。
        std::uint32_t AssignObjectIndices();

        /// @brief すべての要求を取り除く（フレームの終わりに呼ぶ）。
        void Clear() {
            m_opaqueItems.clear();
            m_transparentItems.clear();
            m_particleItems.clear();
            m_spriteItems.clear();
            m_worldTextItems.clear();
            m_worldTextGlyphs.clear();
            m_vegetationItems.clear();
            m_fireVolumeItems.clear();
            m_waterItems.clear();
            m_waterfallItems.clear();
            m_wetnessFlowItems.clear();
            m_terrainSurfaceMaps.clear();
        }

        /// @brief 不透明の列に積まれた要求（OpaquePass が描く）。span はそのフレームの中でだけ有効。
        [[nodiscard]] std::span<const RenderItem> GetOpaqueItems() const { return m_opaqueItems; }

        /// @brief 透明の列に積まれた要求（TransparentPass が描く）。span はそのフレームの中でだけ有効。
        [[nodiscard]] std::span<const RenderItem> GetTransparentItems() const { return m_transparentItems; }

        /// @brief 粒の列に積まれた要求（ParticlePass が描く）。span はそのフレームの中でだけ有効。
        [[nodiscard]] std::span<const ParticleItem> GetParticleItems() const { return m_particleItems; }

        /// @brief 画面の 2D の四角の列に積まれた要求（SpritePass が描く）。span はそのフレームの中でだけ有効。
        [[nodiscard]] std::span<const SpriteItem> GetSpriteItems() const { return m_spriteItems; }

        /// @brief 3D 空間の字の塊の列に積まれた要求（WorldTextPass が描く）。span はそのフレームの中でだけ有効。
        [[nodiscard]] std::span<const WorldTextItem> GetWorldTextItems() const { return m_worldTextItems; }

        /// @brief 3D 空間の字の四角の列（WorldTextItem::m_firstGlyph と m_glyphCount で引く）。span はそのフレームの中でだけ有効。
        [[nodiscard]] std::span<const WorldTextGlyph> GetWorldTextGlyphs() const { return m_worldTextGlyphs; }

        /// @brief 草木の型の列に積まれた要求（VegetationPass が描く）。span はそのフレームの中でだけ有効。
        [[nodiscard]] std::span<const VegetationItem> GetVegetationItems() const { return m_vegetationItems; }

        /// @brief 体積の火の列に積まれた要求（FireVolumePass が読む）。
        [[nodiscard]] std::span<const FireVolumeItem> GetFireVolumeItems() const { return m_fireVolumeItems; }

        /// @brief 水面の列に積まれた要求（WaterPass が読む。9e2w の c②）。
        [[nodiscard]] std::span<const WaterItem> GetWaterItems() const { return m_waterItems; }

        /// @brief 滝の列に積まれた要求（WaterPass と WaterfallParticlePass が読む。9e2w の c⑤）。
        [[nodiscard]] std::span<const WaterfallItem> GetWaterfallItems() const { return m_waterfallItems; }

        /// @brief 頂点の水と流れの列に積まれた要求（WetnessFlowPass が読む。濡れの仕組みの wt2）。
        [[nodiscard]] std::span<const WetnessFlowItem> GetWetnessFlowItems() const { return m_wetnessFlowItems; }

        /// @brief このフレームに GPU へ写す、地形の表面の絵（RenderSystem::Draw が、前の束で写す）。span はそのフレームの中でだけ有効。
        [[nodiscard]] std::span<TerrainSurfaceMaps* const> GetTerrainSurfaceMaps() const { return m_terrainSurfaceMaps; }

    private:
        std::vector<RenderItem> m_opaqueItems;
        std::vector<RenderItem> m_transparentItems;
        std::vector<ParticleItem> m_particleItems;
        std::vector<SpriteItem> m_spriteItems;
        std::vector<WorldTextItem> m_worldTextItems;
        std::vector<WorldTextGlyph> m_worldTextGlyphs;
        std::vector<VegetationItem> m_vegetationItems;
        std::vector<FireVolumeItem> m_fireVolumeItems;
        std::vector<WaterItem> m_waterItems;
        std::vector<WaterfallItem> m_waterfallItems;
        std::vector<WetnessFlowItem> m_wetnessFlowItems;
        std::vector<TerrainSurfaceMaps*> m_terrainSurfaceMaps; ///< 借用（地形の Component が持つ。このフレームの Draw の間だけ使う）
    };
} // namespace Engine
