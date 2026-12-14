// 標準の DebugLine シェーダーのピクセルシェーダー。線の色をそのまま出す（アルファは使わない。不透明で描く）。

// 定数バッファは使わないが、行優先の指定をすべてのシェーダーにそろえるために include する（DX11-HLSL-009）
#include "Common.hlsli"

struct PS_IN
{
    float4 Position : SV_POSITION;
    float4 Color : COLOR0;
};

float4 main(PS_IN In) : SV_TARGET
{
    return In.Color;
}
