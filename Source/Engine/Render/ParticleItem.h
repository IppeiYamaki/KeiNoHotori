#pragma once

#include <cstdint>
#include <span>

#include "Engine/Render/RenderItem.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Texture;

    /// @brief 粒 1 つの描く値（ワールドの位置、板の 1 辺の長さ、色）。ParticlePass が、そのまま GPU の粒ごとの頂点として写す
    ///        （ParticleVS.hlsl の VS_IN と同じ形）。
    struct ParticleInstance {
        Vector3 m_position;
        float m_size = 0.0f; ///< 板の 1 辺の長さ（ワールドの長さ）
        Vector4 m_color;     ///< RGBA（見た目の色。乗算済みでないアルファ。RGB は 1 を超えてもよい。ParticleVS が RGB を sRGB の式で線形に直す（1 を超える値も同じ式で伸びる。2.0 は約 4.95。9e1）。場面の的に 1 を超えた分も残り、ブルームが on ならその閾値（既定 1）を超えた分がにじむ）
    };
    static_assert(sizeof(ParticleInstance) == 32, "ParticleInstance must match the particle input layout (12 + 4 + 16 bytes).");

    /// @brief 粒の混ぜ方。
    enum class ParticleBlendMode : std::uint8_t {
        Additive,   ///< 後ろの色に足す（色 × A。PipelineStateCache.h の BlendStateType::Additive）。順によらず同じ絵になるので、粒を並べ替えない
        AlphaBlend, ///< 乗算済みでないアルファで混ぜる（PipelineStateCache.h の BlendStateType::AlphaBlend）。ParticlePass が粒をカメラから遠い順に描く
    };

    /// @brief 粒の描画の要求（出す物 1 つ分）。1 フレームだけ生きる値型。RenderQueue::SubmitParticles で積み、ParticlePass が描く。
    /// @note  粒の列とテクスチャは借用（積んだ Component が、そのフレームの Draw まで持っている前提。RenderItem の Mesh とスキンの行と同じ）。
    struct ParticleItem {
        std::span<const ParticleInstance> m_particles; ///< 借用。空の要求は RenderQueue::SubmitParticles が積まない
        const Texture* m_texture = nullptr;            ///< 借用。nullptr なら、ParticlePass が持つ丸い粒のテクスチャで描く
        ParticleBlendMode m_blendMode = ParticleBlendMode::Additive;
        Vector3 m_origin; ///< 出す物どうしを並べ替える距離を測る所（出す物の位置）
        RenderLayer m_layer = RenderLayer::Default;
        std::uint16_t m_orderInLayer = 0;
        /// 並べ替えのキー（RenderQueue::Sort が、透明の列と同じ形で作る。上位から 層 → カメラから遠い順 → 層の中の順）
        std::uint64_t m_sortKey = 0;
    };
} // namespace Engine
