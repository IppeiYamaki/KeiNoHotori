// 切り抜き（Cutout）の Material の物の影を描くピクセルシェーダー（ShadowPass）。色は出さず、基本色のテクスチャのアルファ × 基本色の A が
// 切り抜きの境目より小さい画素を捨てて、穴の形の影にする（LitPS と同じ比べ方）。ほかの物の影は、ピクセルシェーダーを置かずに描く。

#include "Common.hlsli"

// ShadowVertex.hlsli の VS_SHADOW_OUT と対応する
// ShadowVertex.hlsli の VS_SHADOW_OUT と対応する
struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
};

void main(PS_IN In)
{
    const float alpha = GetBaseColorTexture().Sample(g_LinearWrapSampler, In.TexCoord).a * g_baseColor.a;
    clip(alpha - g_alphaCutoff);
}
