// 標準の DebugLine シェーダーの頂点シェーダー。デバッグの線の頂点（ワールドの位置）をクリップ空間へ変換する。

#include "Common.hlsli"

struct VS_IN
{
    float3 Position : POSITION0;
    float4 Color : COLOR0;
};

struct VS_OUT
{
    float4 Position : SV_POSITION;
    float4 Color : COLOR0;
};

VS_OUT main(VS_IN In)
{
    VS_OUT Out;
    // 線の頂点はワールドの位置なので、ワールド行列は掛けない
    Out.Position = mul(float4(In.Position, 1.0f), g_viewProjection);
    Out.Color = In.Color;
    return Out;
}
