// 雲の影（9e2w の b③）。物の位置から平行光源の向きに雲の層まで進んだ点の雲の濃さ（形だけ。細かい凹凸は引かない）で、光を弱める（1 が雲の影なし）。式は Clouds.hlsli を空と分け合う。
// 雲の影の強さが 0（雲なし、空が off、太陽が地平線の下）なら、ちょうど 1 を返す（雲の無い絵は、雲の影を入れる前とビットまで同じ）。
// Shadow.hlsli の ComputeShadowPS が、影を受ける物にだけ掛ける（問 b-4 の A）。関数は途中で return しない（Shadow.hlsli と同じ書き方）。
#ifndef ENGINE_CLOUD_SHADOW_HLSLI
#define ENGINE_CLOUD_SHADOW_HLSLI

#include "Common.hlsli"
#include "Clouds.hlsli"

// 光がこれより寝ている（光の上向きの成分が小さい）ときは、雲の影を薄めて 0 にする（遠くの雲の影が地面に長く伸びすぎない）
static const float CLOUD_SHADOW_MIN_LIGHT_UP = 0.05f;
static const float CLOUD_SHADOW_FADE_LIGHT_UP = 0.15f;
static const float CLOUD_SHADOW_METER_TO_KM = 0.001f;

float ComputeCloudShadowPS(float3 worldPosition)
{
    float result = 1.0f;
    [branch]
    if (g_cloudShadowStrength > 0.0f)
    {
        const float3 toLight = -normalize(g_lightDirection);
        const float lightUp = toLight.y;
        const float height = g_cloudShadowHeight - worldPosition.y;
        if (lightUp > CLOUD_SHADOW_MIN_LIGHT_UP && height > 0.0f)
        {
            // 雲の層の上の点の水平の位置（km）に、風のずれを足して模様を引く
            const float2 position = (worldPosition.xz + toLight.xz * (height / lightUp)) * CLOUD_SHADOW_METER_TO_KM + g_cloudShadowOffset;
            Texture2D<float2> noise = ResourceDescriptorHeap[g_cloudShadowNoiseIndex];
            const float density = EvaluateCloudShapeDensity(noise, position * g_cloudShadowInvScale, g_cloudShadowCoverage);
            const float fade = smoothstep(CLOUD_SHADOW_MIN_LIGHT_UP, CLOUD_SHADOW_FADE_LIGHT_UP, lightUp);
            result = 1.0f - g_cloudShadowStrength * fade * GetCloudOpacity(density, g_cloudShadowThickness);
        }
    }
    return result;
}

#endif // ENGINE_CLOUD_SHADOW_HLSLI
