// 場面の霞（9e2w の a⑤）。FrameCB（b0）の霞の値を読み、Atmosphere.hlsli の霞の表の引き方で、カメラからの位置の差に霞を掛ける。
// 霞のパス（AtmosphereHazePS.hlsl。不透明の物）と、Engine の透明の物（Lit・Pbr・Toon・Unlit の出口。MaterialCB の印 MATERIAL_FLAG_ATMOSPHERE_HAZE）が共有する。
// 霞の表はメインの視点の錐台で作り、編集用の視点と空が off のフレームは FrameCB の霞の値が 0（g_hazeDistanceScale = 0）で、何も掛けない（追加の問 12・14）。
#ifndef ENGINE_ATMOSPHERE_HAZE_HLSLI
#define ENGINE_ATMOSPHERE_HAZE_HLSLI

#include "Common.hlsli"
#include "Fog.hlsli"

// 霞の表の形と引き方だけを読む（空の表の式の、半径の定数は要らない）
#define ATMOSPHERE_HAZE_ONLY
#include "Atmosphere.hlsli"
#undef ATMOSPHERE_HAZE_ONLY

// このフレームのこの視点に霞を掛けるか
bool IsSceneAtmosphereHazeActive()
{
    return g_hazeDistanceScale > 0.0f;
}

// メインの視点の画面の UV と、カメラから位置へのワールドの差から、霞を作る（霧の項の置き場 AddAtmosphereFogTerm も通す。問 9）
AtmosphereHaze EvaluateSceneAtmosphereHaze(float2 uv, float3 cameraOffset)
{
    Texture3D<float4> scatterTable = ResourceDescriptorHeap[g_hazeScatterIndex];
    Texture3D<float4> transmittanceTable = ResourceDescriptorHeap[g_hazeTransmittanceIndex];
    const float distanceKm = length(cameraOffset) * g_hazeDistanceScale;
    AtmosphereHaze haze = SampleAtmosphereHaze(scatterTable, transmittanceTable, g_LinearClampSampler, uv, distanceKm);
    AddAtmosphereFogTerm(haze, cameraOffset, distanceKm);
    return haze;
}

// 透明の物の出口で呼ぶ。印が立っていて霞か霧（天気の見た目の w3）が on のフレームだけ、色に霞と霧を掛ける（A は変えない。乗算済みでないアルファで混ぜるので、混ぜた後も
// 「後ろの色 × (1 − A) + (色 × 透過 + 散った光) × A」になる）。印か霞の無いフレームは、色をそのまま返す（絵を変えない）
float4 ApplyTransparentAtmosphereHazePS(float4 color, float3 worldPosition)
{
    const bool isHazeActive = IsSceneAtmosphereHazeActive();
    const bool isFogActive = IsSceneFogActive();
    if ((g_materialFlags & MATERIAL_FLAG_ATMOSPHERE_HAZE) == 0 || (!isHazeActive && !isFogActive))
    {
        return color;
    }
    float3 hazed = color.rgb;
    if (isFogActive && !isHazeActive)
    {
        const SceneFog fog = EvaluateSceneFog(worldPosition - g_cameraPosition);
        return float4(hazed * fog.transmittance + fog.inscatter, color.a);
    }
    // 霞の表の位置は、メインの視点のクリップ空間の xy（表を作った錐台と同じ）
    const float4 clip = mul(float4(worldPosition, 1.0f), g_viewProjection);
    if (clip.w <= 0.0f)
    {
        return color;
    }
    const float2 ndc = clip.xy / clip.w;
    const float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    const AtmosphereHaze haze = EvaluateSceneAtmosphereHaze(uv, worldPosition - g_cameraPosition);
    hazed = ApplyAtmosphereHaze(color.rgb, haze, g_hazeExposure);
    if (isFogActive)
    {
        const SceneFog fog = EvaluateSceneFog(worldPosition - g_cameraPosition);
        hazed = hazed * fog.transmittance + fog.inscatter;
    }
    return float4(hazed, color.a);
}

#endif // ENGINE_ATMOSPHERE_HAZE_HLSLI
