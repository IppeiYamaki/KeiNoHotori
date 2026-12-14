// 大気の表（9e2w の a③）を作る 4 つの計算シェーダーが共有する物。定数（b13）、高さごとの媒質、位相、1 点の散乱の光源の項。
// 考え方は Hillaire 2020（Atmosphere.hlsli の先頭）で、式は自作（FW12-LIB-002）。太陽の明るさを 1 として積分し、空の見え方と霞の表に書くときに
// ATMOSPHERE_SUN_ILLUMINANCE を掛ける（露出は掛けない。読む側が掛ける）。
#ifndef ENGINE_ATMOSPHERE_BUILD_HLSLI
#define ENGINE_ATMOSPHERE_BUILD_HLSLI

// ShaderConstants.h の AtmosphereBuildCB と同じ並び（160 バイト）。番号は kAtmosphereBuildBufferSlot
cbuffer AtmosphereBuildBuffer : register(b13)
{
    float4x4 g_atmosphereInverseViewProjection; // 霞の表: ビューの回転と投影の逆（空のパスと同じ行列）
    float3 g_atmosphereRayleighScattering;      // 地表の Rayleigh の散乱（1/km）
    float g_atmosphereMieScattering;            // 地表の Mie の散乱（1/km）
    float3 g_atmosphereOzoneAbsorption;         // オゾンの層の中心の吸収（1/km）
    float g_atmosphereMieAbsorption;            // 地表の Mie の吸収（1/km）
    float3 g_atmosphereGroundAlbedo;            // 地面の反射率（線形）
    uint g_atmosphereOutputIndex;               // 書く先の UAV の枡の番号
    float3 g_atmosphereSunDirection;            // 太陽へ向かう向き（長さ 1）
    uint g_atmosphereTransmittanceIndex;        // 透過の表の SRV の枡の番号
    uint g_atmosphereMultiScatterIndex;         // 多重散乱の表の SRV の枡の番号
    uint g_atmosphereOutputWidth;               // 書く先の幅
    uint g_atmosphereOutputHeight;              // 書く先の高さ
    uint g_atmosphereOutputDepth;               // 書く先の奥行き（3D だけ）
    float g_atmosphereGroundRadius;             // 地面の半径（km）
    float g_atmosphereViewRadius;               // 視点の半径（km。カメラの高さから作る）
    uint g_atmosphereSecondOutputIndex;         // 2 枚目の書く先の UAV の枡の番号（霞の透過（RGB）の 3D の表だけ。9e2w の a⑤）
    float g_pad23;
};

// 大気の式の半径は、この定数の欄を読む
#define ATMOSPHERE_GROUND_RADIUS g_atmosphereGroundRadius
#define ATMOSPHERE_VIEW_RADIUS g_atmosphereViewRadius
#include "Atmosphere.hlsli"

// 密度が 1/e になる高さ（km）と、オゾンの層の中心と半分の幅（km）
static const float ATMOSPHERE_RAYLEIGH_HEIGHT = 8.0f;
static const float ATMOSPHERE_MIE_HEIGHT = 1.2f;
static const float ATMOSPHERE_OZONE_CENTER = 25.0f;
static const float ATMOSPHERE_OZONE_HALF_WIDTH = 15.0f;
// Mie の位相の非対称の値
static const float ATMOSPHERE_MIE_G = 0.8f;
// 太陽の明るさ（線形の値。既定の露出で、今の空と近い明るさになる値）
static const float ATMOSPHERE_SUN_ILLUMINANCE = 5.0f;

// ある高さの媒質
struct AtmosphereMedium
{
    float3 rayleighScattering;
    float mieScattering;
    float3 scattering; // Rayleigh と Mie の和
    float3 extinction; // 散乱と吸収の和
};

AtmosphereMedium GetAtmosphereMedium(float radius)
{
    const float altitude = max(radius - ATMOSPHERE_GROUND_RADIUS, 0.0f);
    const float rayleighDensity = exp(-altitude / ATMOSPHERE_RAYLEIGH_HEIGHT);
    const float mieDensity = exp(-altitude / ATMOSPHERE_MIE_HEIGHT);
    const float ozoneDensity = max(1.0f - abs(altitude - ATMOSPHERE_OZONE_CENTER) / ATMOSPHERE_OZONE_HALF_WIDTH, 0.0f);
    AtmosphereMedium medium;
    medium.rayleighScattering = g_atmosphereRayleighScattering * rayleighDensity;
    medium.mieScattering = g_atmosphereMieScattering * mieDensity;
    medium.scattering = medium.rayleighScattering + medium.mieScattering;
    medium.extinction = medium.scattering + (g_atmosphereMieAbsorption * mieDensity) + g_atmosphereOzoneAbsorption * ozoneDensity;
    return medium;
}

// Rayleigh の位相
float GetAtmosphereRayleighPhase(float cosine)
{
    return 3.0f / (16.0f * ATMOSPHERE_PI) * (1.0f + cosine * cosine);
}

// Mie の位相（Cornette-Shanks の形）
float GetAtmosphereMiePhase(float cosine)
{
    const float g = ATMOSPHERE_MIE_G;
    const float g2 = g * g;
    const float denominator = max(1.0f + g2 - 2.0f * g * cosine, 1e-4f);
    return 3.0f / (8.0f * ATMOSPHERE_PI) * ((1.0f - g2) * (1.0f + cosine * cosine)) / ((2.0f + g2) * denominator * sqrt(denominator));
}

// 多重散乱の表の位置（x は太陽の高さの cos、y は高さの割合）
float2 GetAtmosphereMultiScatterUv(float radius, float muSun)
{
    return float2(saturate(muSun * 0.5f + 0.5f), saturate((radius - ATMOSPHERE_GROUND_RADIUS) / (ATMOSPHERE_TOP_RADIUS - ATMOSPHERE_GROUND_RADIUS)));
}

// 視線の上の 1 点に、太陽（1 回の散乱）と多重散乱から入る光（太陽の明るさ 1 あたり）
float3 GetAtmosphereInScatter(Texture2D<float4> transmittance, Texture2D<float4> multiScatter, float3 position, float3 ray, float3 sunDirection, AtmosphereMedium medium)
{
    const float radius = length(position);
    const float muSun = dot(position, sunDirection) / radius;
    const float3 sunTransmittance = ReadAtmosphereSunTransmittance(transmittance, radius, muSun);
    const float cosine = dot(ray, sunDirection);
    const float3 single = (medium.rayleighScattering * GetAtmosphereRayleighPhase(cosine) + medium.mieScattering * GetAtmosphereMiePhase(cosine)) * sunTransmittance;
    const float3 multiple = medium.scattering * SampleAtmosphereTable(multiScatter, GetAtmosphereMultiScatterUv(radius, muSun)).rgb;
    return single + multiple;
}

#endif // ENGINE_ATMOSPHERE_BUILD_HLSLI
