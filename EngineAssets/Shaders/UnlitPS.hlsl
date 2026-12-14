// 標準の Unlit シェーダーのピクセルシェーダー（Lit の無灯り版）。材質の基本色（MaterialBuffer の g_baseColor）をそのまま出す。
// 頂点シェーダーは LitVS（入力は ModelVertex.hlsli の VS_OUT と同じ並び。使わない欄も書く）。テクスチャも光も読まない
// （DirectX12_Framework の 2 の段で、ルート CBV（b0〜b2）だけで箱を描くための物。テクスチャを掛ける形にするかは 3 の段で決める）。

#include "AtmosphereHaze.hlsli"

struct PS_IN
{
    float4 Position : SV_POSITION;
    float3 WorldNormal : NORMAL0;
    float2 TexCoord : TEXCOORD0;
    float3 WorldPosition : TEXCOORD1;
    nointerpolation uint ObjectInstance : OBJECT_INSTANCE; // 物の表を読まないので使わない
};

float4 main(PS_IN In) : SV_TARGET
{
    // 透明の物は、自分で霞を掛ける（不透明の物は霞のパスが掛ける。9e2w の a⑤）
    return ApplyTransparentAtmosphereHazePS(g_baseColor, In.WorldPosition);
}
