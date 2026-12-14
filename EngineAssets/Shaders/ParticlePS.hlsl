// 標準の Particle シェーダーのピクセルシェーダー。粒のテクスチャ（t0）を端を伸ばすサンプラー（s1）で読み、粒の色を掛ける（光は当てない）。
// 混ぜ方（加算かアルファか）は ParticlePass がブレンドの状態で選ぶ。

#include "Common.hlsli"

struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
    float4 Color : COLOR0;
};

float4 main(PS_IN In) : SV_TARGET
{
    // 粒のテクスチャは基本色のテクスチャと同じ番号 0 に置く（ParticlePass が要求ごとに置く。無い要求には丸い粒のテクスチャ）。
    // 板の縁で反対の縁の色が混ざらないように、端を伸ばす s1 で読む
    const float4 texel = GetBaseColorTexture().Sample(g_LinearClampSampler, In.TexCoord);
    return texel * In.Color;
}
