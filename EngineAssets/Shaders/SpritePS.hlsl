// 標準の Sprite シェーダーのピクセルシェーダー。画面の 2D の四角のテクスチャ（t0）を端を伸ばすサンプラー（s1）で読み、四角の色を掛ける（光は当てない）。
// 混ぜ方（乗算済みでないアルファ）、深度（書かない）、両面は、SpritePass が PSO の鍵（MakePipelineStateKey）に焼く。

#include "Common.hlsli"

struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
    float4 Color : COLOR0;
    float4 OutlineColor : COLOR1;  // 縁取りの色（SpriteText だけが使う。ここでは読まない）
    float4 TextParams : TEXCOORD1; // 字の値（SpriteText だけが使う。ここでは読まない）
};

float4 main(PS_IN In) : SV_TARGET
{
    // 四角のテクスチャは基本色のテクスチャと同じ番号 0 に置く（SpritePass が、テクスチャが同じ続きごとに置く。無い四角には 1×1 の白）
    const float4 color = GetBaseColorTexture().Sample(g_LinearClampSampler, In.TexCoord) * In.Color;
    return color;
}
