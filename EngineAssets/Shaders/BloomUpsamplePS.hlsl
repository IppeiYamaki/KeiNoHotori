// ブルームの拡大。小さい段（t5）を 3 × 3 のテント（1 2 1 / 2 4 2 / 1 2 1 を 16 で割る）で読み、1 つ大きい段へ出す
// （PostEffectPass が加算のブレンドで、その段の縮小の結果に足す。A = 1 を出すので、色は ONE / ONE と同じ）。

#include "FullScreen.hlsli"

float4 main(VS_FULL_SCREEN_OUT In) : SV_TARGET
{
    const float2 texel = GetPostEffectSourceTexelSizePS();
    const float2 uv = In.TexCoord;
    const float3 corners =
        GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(-texel.x, -texel.y), 0).rgb +
        GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(texel.x, -texel.y), 0).rgb +
        GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(-texel.x, texel.y), 0).rgb +
        GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(texel.x, texel.y), 0).rgb;
    const float3 edges =
        GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(0.0f, -texel.y), 0).rgb +
        GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(-texel.x, 0.0f), 0).rgb +
        GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(texel.x, 0.0f), 0).rgb +
        GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(0.0f, texel.y), 0).rgb;
    const float3 center = GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv, 0).rgb;
    return float4((corners + edges * 2.0f + center * 4.0f) / 16.0f, 1.0f);
}
