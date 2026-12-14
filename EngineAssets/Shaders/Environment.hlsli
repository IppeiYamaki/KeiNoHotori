// 空から作る環境の光（9e1c）の、作る側と読む側が共有する物。拡散の球面調和（l ≦ 2 の 9 係数。実の正規直交の基底）の基底の値。
// 球面調和の係数は、作る側（EnvironmentHarmonicsCS）が、空の明るさを基底に射影し、余弦の畳み込み（l = 0, 1, 2 で π、2π/3、π/4）を π で割った値を
// 掛けて書く。読む側が係数 × 基底を足すと、「その法線の面が受ける光 / π」になり、環境光の色（g_ambientColor）と同じ単位になる
// （一様な空の明るさ L なら、どの法線でも L。白い拡散の面は L に見える）。
// 読む側（Pbr と Lit のピクセルシェーダー）は、FrameCB の g_environmentIntensity が 0 より大きいフレームだけ、EvaluateEnvironmentDiffusePS と
// SampleEnvironmentSpecularPS を呼ぶ（0 のフレームは、テクスチャの番号 12 と 13 に白の 2D が置いてあり、TextureCube では引けない）。
#ifndef ENGINE_ENVIRONMENT_HLSLI
#define ENGINE_ENVIRONMENT_HLSLI

#include "Common.hlsli"

// 球面調和の係数の数（9 × 1 のテクスチャの横の画素の数）
static const uint ENVIRONMENT_HARMONICS_COUNT = 9;

// 球面調和の基底の値（index 番目。direction は長さ 1 の向き。並びは l = 0、l = 1 の y・z・x、l = 2 の xy・yz・(3z² − 1)・xz・(x² − y²)）
float EvaluateHarmonicsBasis(float3 direction, uint index)
{
    const float x = direction.x;
    const float y = direction.y;
    const float z = direction.z;
    float value = 0.282095f;
    switch (index)
    {
    case 1: value = 0.488603f * y; break;
    case 2: value = 0.488603f * z; break;
    case 3: value = 0.488603f * x; break;
    case 4: value = 1.092548f * x * y; break;
    case 5: value = 1.092548f * y * z; break;
    case 6: value = 0.315392f * (3.0f * z * z - 1.0f); break;
    case 7: value = 1.092548f * x * z; break;
    case 8: value = 0.546274f * (x * x - y * y); break;
    default: break;
    }
    return value;
}

// 余弦の畳み込みを π で割った値（l = 0 は 1、l = 1 は 2/3、l = 2 は 1/4）
float GetHarmonicsCosineWeight(uint index)
{
    return index == 0 ? 1.0f : (index < 4 ? 2.0f / 3.0f : 0.25f);
}

// 法線の向きの環境の拡散（球面調和の係数 × 基底の和。環境光の色と同じ単位。強さ g_environmentIntensity は呼ぶ側が掛ける）
float3 EvaluateEnvironmentDiffusePS(float3 normal)
{
    const Texture2D harmonics = GetEnvironmentHarmonics();
    float3 sum = float3(0.0f, 0.0f, 0.0f);
    [unroll]
    for (uint i = 0; i < ENVIRONMENT_HARMONICS_COUNT; ++i)
    {
        sum += harmonics.Load(int3(i, 0, 0)).rgb * EvaluateHarmonicsBasis(normal, i);
    }
    // 9 係数の近似は、明るさの差が大きい空で負の値を出しうるので、0 で止める
    return max(sum, 0.0f);
}

// 反射の向きと粗さの環境の鏡面（前もって畳んだキューブマップを、ミップ = 粗さ × 一番下のミップの番号で読む。強さは呼ぶ側が掛ける）
float3 SampleEnvironmentSpecularPS(float3 reflection, float roughness)
{
    return GetEnvironmentMap().SampleLevel(g_LinearClampSampler, reflection, roughness * g_environmentMaxMipLevel).rgb;
}

#endif // ENGINE_ENVIRONMENT_HLSLI
