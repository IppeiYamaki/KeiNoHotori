// スキンの物の頂点の位置を、頂点モーフの差分と骨の行で動かし、レイの影の BLAS の入力のバッファに書く計算シェーダー（7c-1 の ③。RaytracingScene が、
// スキンの物ごとにフレームに 1 回流す）。式は LitSkinnedVS と同じ（差分を足してからスキンする。モデルの空間のまま。ワールドへはインスタンスの行列で移す）。
// ルートシグネチャは RaytracingScene の計算のルートシグネチャ（b4 の骨の行と b10 の数はルート CBV と定数、t0〜t2 と u0 はルートの SRV と UAV）。

#include "Skinning.hlsli"

static const uint VERTEX_SIZE = 32;      // 元の頂点の大きさ（C++ の VertexPositionNormalTexture。位置が頭）
static const uint SKIN_WEIGHT_SIZE = 24; // スキンの重みの大きさ（C++ の VertexSkinWeights。骨の番号 16 ビット × 4、重み float × 4）
static const uint POSITION_SIZE = 12;    // 差分と書く位置の大きさ（float3）

cbuffer SkinDispatchBuffer : register(b10)
{
    uint g_skinVertexCount; // 頂点の数
    uint g_hasMorphOffsets; // 1 なら g_MorphOffsets の差分を足す（モーフの無い物は 0）
};

ByteAddressBuffer g_SourceVertices : register(t0);     // 元の頂点（Mesh の頂点バッファ）
ByteAddressBuffer g_SkinWeights : register(t1);        // スキンの重み（Mesh のスロット 2 のバッファ）
ByteAddressBuffer g_MorphOffsets : register(t2);       // 頂点モーフの差分（リングの区画。無い物は読まない）
RWByteAddressBuffer g_SkinnedPositions : register(u0); // スキンした位置（物ごとのバッファ。BLAS の入力）

[numthreads(64, 1, 1)]
void main(uint3 DispatchThreadId : SV_DispatchThreadID)
{
    const uint vertex = DispatchThreadId.x;
    if (vertex < g_skinVertexCount)
    {
        float3 position = asfloat(g_SourceVertices.Load3(vertex * VERTEX_SIZE));
        if (g_hasMorphOffsets != 0)
        {
            position += asfloat(g_MorphOffsets.Load3(vertex * POSITION_SIZE));
        }
        const uint2 packedIndices = g_SkinWeights.Load2(vertex * SKIN_WEIGHT_SIZE);
        const uint4 boneIndices = uint4(packedIndices.x & 0xFFFFu, packedIndices.x >> 16, packedIndices.y & 0xFFFFu, packedIndices.y >> 16);
        const float4 boneWeights = asfloat(g_SkinWeights.Load4(vertex * SKIN_WEIGHT_SIZE + 8));
        float3 skinnedPosition;
        float3 skinnedNormal;
        SkinPositionNormal(position, float3(0.0f, 0.0f, 1.0f), boneIndices, boneWeights, skinnedPosition, skinnedNormal);
        g_SkinnedPositions.Store3(vertex * POSITION_SIZE, asuint(skinnedPosition));
    }
}
