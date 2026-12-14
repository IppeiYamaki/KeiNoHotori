// ポストエフェクトの全画面の三角形（FullScreenVS）の出力と、PostEffectPass の PS が共有する読み方と、出口のディザ（出口の曲線は ToneMapping.hlsli。9e1）。
// 入力（t5）と合成が読むブルームの 0 段（t6）、b6 の値は Common.hlsli（C++ は ShaderConstants.h）。
#ifndef ENGINE_FULL_SCREEN_HLSLI
#define ENGINE_FULL_SCREEN_HLSLI

#include "Common.hlsli"

// 抽出と縮小で、読んだ値をこの範囲に収める（NaN と負の値を消し、1 画素の大きな値が広く光らないように）
static const float BLOOM_MAX_VALUE = 64.0f;

// 出口のディザの 1 段（合成が出す先の 8 ビットの UNORM に頼る。出す先は裏のバッファか、FXAA が on なら PostEffectPass の中間の的。どちらかの形式を変えたら直す）
static const float OUTPUT_DITHER_STEP = 1.0f / 255.0f;

struct VS_FULL_SCREEN_OUT
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0; // 画面の UV（左上 (0, 0)、右下 (1, 1)）
};

// 入力（t5）の 1 テクセルの大きさ（UV）
float2 GetPostEffectSourceTexelSizePS()
{
    float width;
    float height;
    GetPostEffectSourceTexture().GetDimensions(width, height);
    return 1.0f / float2(width, height);
}

// 入力（t5）を、uv から ±1 テクセルずらした 4 か所で双線形に読み、平均する（4 × 4 テクセルの平均。1/2 に縮める段で使う）。
// 読んだ値は、それぞれ 0〜BLOOM_MAX_VALUE に収める（D3D11 の max と min は、NaN でない方を返す）
float3 SampleBloomBox4PS(float2 uv)
{
    const float2 texel = GetPostEffectSourceTexelSizePS();
    const float3 sum =
        min(max(GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(-texel.x, -texel.y), 0).rgb, 0.0f), BLOOM_MAX_VALUE) +
        min(max(GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(texel.x, -texel.y), 0).rgb, 0.0f), BLOOM_MAX_VALUE) +
        min(max(GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(-texel.x, texel.y), 0).rgb, 0.0f), BLOOM_MAX_VALUE) +
        min(max(GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv + float2(texel.x, texel.y), 0).rgb, 0.0f), BLOOM_MAX_VALUE);
    return sum * 0.25f;
}

// 画素の位置（SV_POSITION.xy。画素の中心）から 0〜1 の揺らぎを作る（隣の画素と相関の小さい、画素の位置だけで決まる模様。時間では揺らさない）
float InterleavedGradientNoisePS(float2 pixel)
{
    return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
}

// 出口のディザ。8 ビットに丸める前の色に、画素の位置で決まる ±1 段の揺らぎを足して、なだらかな所の縞を消す。
// 一様な揺らぎを三角の分布に写し（段の境の近くに集まり、明るさによらず粒の目立ち方が同じになる）、RGB に同じ値を足す（色のちらつきを出さない）。
// 0 と 1 から 1 段の内側では揺らぎを弱め、ちょうど 0 と 1 は変えない（黒い輪郭線と白をそのまま残す）
float3 ApplyOutputDitherPS(float3 color, float2 pixel)
{
    const float uniformNoise = InterleavedGradientNoisePS(pixel) * 2.0f - 1.0f;                 // −1〜1 の一様
    const float triangularNoise = sign(uniformNoise) * (1.0f - sqrt(1.0f - abs(uniformNoise))); // −1〜1 の三角の分布
    const float3 amplitude = saturate(min(color, 1.0f - color) / OUTPUT_DITHER_STEP);           // 0 と 1 の近くで弱める
    return color + triangularNoise * amplitude * OUTPUT_DITHER_STEP;
}

#endif // ENGINE_FULL_SCREEN_HLSLI
