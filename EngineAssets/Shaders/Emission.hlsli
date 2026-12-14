// 材質の発光（LitPS と ToonPS が、光と影（Toon はトゥーンも）の後の色に足す）。足す色 = 基本色 × 基本色のテクスチャの色 × 発光の強さ（× マスク）。
// 強さが 0（既定）なら、足す色はちょうど 0 で、発光を入れる前と同じ色になる（分かれ道は作らない）。
// 光らせた所がにじむのは、足した後の色がカメラのブルームの閾値を超えたときだけ（ブルームが off のカメラでは、明るくなるだけでにじまない）。
// 材質ごとの印で、基本色のテクスチャのアルファを発光のマスクとして読む。
#ifndef ENGINE_EMISSION_HLSLI
#define ENGINE_EMISSION_HLSLI

#include "Common.hlsli"

static const uint EMISSION_MASK_BASE_COLOR_ALPHA = 1u; // Engine::EmissionMask::BaseColorAlpha と同じ値（RenderItemDrawer.cpp の static_assert で確かめる）

// 材質の発光の色（光と影の後の色に足す）。texColor は基本色のテクスチャの色（テクスチャの無い Material は、描く部品が置く 1×1 の白で、A も 1）。
// マスクが基本色のテクスチャのアルファなら、アルファを強さに掛ける（アルファ 0 の所は光らない）。マスクなしなら、材質の全体が同じ強さで光る
float3 ComputeEmissionColorPS(float4 texColor, float3 baseColor)
{
    const float mask = g_emissionMask == EMISSION_MASK_BASE_COLOR_ALPHA ? texColor.a : 1.0f;
    return baseColor * texColor.rgb * (g_emissionStrength * mask);
}

// 材質の発光（基本色は cbuffer の色。Lit が呼ぶ。見た目の色で計算する Toon は、見た目の色に戻した基本色で ComputeEmissionColorPS を呼ぶ。9e1）
float3 ComputeEmissionPS(float4 texColor)
{
    return ComputeEmissionColorPS(texColor, g_baseColor.rgb);
}

#endif // ENGINE_EMISSION_HLSLI
