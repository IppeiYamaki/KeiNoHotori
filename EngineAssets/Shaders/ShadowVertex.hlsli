// 影の絵を描く頂点シェーダー（静的な版とスキンの版）が共有する、出力の形と式。
#ifndef ENGINE_SHADOW_VERTEX_HLSLI
#define ENGINE_SHADOW_VERTEX_HLSLI

#include "Common.hlsli"

// 影の頂点シェーダーの出力（ShadowCutoutPS の PS_IN と対応する）
struct VS_SHADOW_OUT
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
};

// モデルの空間の位置を、今描いている段の光のクリップ空間へ変換する
VS_SHADOW_OUT MakeShadowVertex(float3 position, float2 texCoord)
{
    VS_SHADOW_OUT Out;
    const float4 worldPosition = mul(float4(position, 1.0f), LoadObjectWorld()); // 物の表から読む（DOD-1 の ③）
    Out.Position = mul(worldPosition, g_shadowCasterViewProjection);
    Out.TexCoord = texCoord;
    return Out;
}

#endif // ENGINE_SHADOW_VERTEX_HLSLI
