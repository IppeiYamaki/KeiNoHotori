// スキン（線形の混ぜ方）。スキンの版の頂点シェーダーが include する。
// 骨 1 本のスキンの行列 S（行ベクトルの形で p' = (p, 1) × S）は、0〜2 列を b4 の SkinBuffer に float4 の 3 行で持つ
// （ModelPose::WriteSkinRows が書く）。p' = (dot(r0, (p, 1)), dot(r1, (p, 1)), dot(r2, (p, 1)))。
#ifndef ENGINE_SKINNING_HLSLI
#define ENGINE_SKINNING_HLSLI

#include "Common.hlsli"

// 4 本の骨の行を重みで混ぜ、モデルの空間の位置と法線をスキンする（重みの和は 1 に直さない。使わない枠は重み 0）。
// 法線は行列の 3×3 で回す（PMX の骨は回転と移動だけなので、逆転置は要らない）。長さは、使う側が直す
void SkinPositionNormal(float3 position, float3 normal, uint4 boneIndices, float4 boneWeights, out float3 outPosition, out float3 outNormal)
{
    float4 row0 = 0.0f;
    float4 row1 = 0.0f;
    float4 row2 = 0.0f;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        const uint first = boneIndices[i] * SKIN_ROWS_PER_BONE;
        row0 += g_skinRows[first] * boneWeights[i];
        row1 += g_skinRows[first + 1] * boneWeights[i];
        row2 += g_skinRows[first + 2] * boneWeights[i];
    }
    const float4 position1 = float4(position, 1.0f);
    outPosition = float3(dot(row0, position1), dot(row1, position1), dot(row2, position1));
    outNormal = float3(dot(row0.xyz, normal), dot(row1.xyz, normal), dot(row2.xyz, normal));
}

#endif // ENGINE_SKINNING_HLSLI
