// 場面の霧（天気の見た目の w3）。FrameCB（b0）の霧の欄と、霧の箱の記録（UploadRing の生の SRV。C++ の FogVolumeRecord）を読み、カメラから位置までの線に沿った
// 霧の透過（どの色も同じ 1 つの値）と、散った光（霧の色 × (1 − 透過)。露出の前）を、解析の式で出す（光の歩みはしない）。
// 霞のパス（AtmosphereHazePS.hlsl。不透明の物と空）と、Engine の透明の物（AtmosphereHaze.hlsli の ApplyTransparentAtmosphereHazePS）が共有する。
// - 高さの霧: 濃さ d(y) = 濃さ × exp(−落ち方 × (y − 基準の高さ))。線に沿った積分は、カメラの高さの濃さ × 長さ × (1 − exp(−落ち方 × 高さの差)) / (落ち方 × 高さの差)。
// - 霧の箱: 線を箱の単位の立方体へ移し、面との交わりの長さ × 濃さ × 縁と高さの落ち方（交わりの真ん中の点で決める簡易の形）。
#ifndef ENGINE_FOG_HLSLI
#define ENGINE_FOG_HLSLI

#include "Common.hlsli"

static const uint FOG_VOLUME_RECORD_STRIDE = 64; // 霧の箱の記録 1 つのバイト数（C++ の sizeof(FogVolumeRecord) と同じ）

// 霧を掛けた結果（透過と、足す光）
struct SceneFog
{
    float transmittance;
    float3 inscatter;
};

// このフレームのこの視点に霧を掛けるか（高さの霧か、霧の箱がある）
bool IsSceneFogActive()
{
    return g_fogDensity > 0.0f || g_fogVolumeCount > 0;
}

// x = 落ち方 × 高さの差 のときの (1 − exp(−x)) / x（x が 0 に近い所は 1 − x / 2）
float ComputeFogHeightIntegralFactor(float x)
{
    return abs(x) < 1.0e-3f ? 1.0f - 0.5f * x : (1.0f - exp(-x)) / x;
}

// 高さの霧の、カメラから cameraOffset 先までの光学的な厚さ
float ComputeHeightFogOpticalDepth(float3 cameraOffset)
{
    if (g_fogDensity <= 0.0f)
    {
        return 0.0f;
    }
    const float distance = length(cameraOffset);
    // カメラの高さの濃さ（指数がとても大きくならないよう、基準よりずっと下は止める）
    const float cameraDensity = g_fogDensity * exp(min(-g_fogHeightFalloff * (g_cameraPosition.y - g_fogBaseHeight), 80.0f));
    return cameraDensity * distance * ComputeFogHeightIntegralFactor(g_fogHeightFalloff * cameraOffset.y);
}

// 霧の箱 1 つの、カメラから cameraOffset 先までの光学的な厚さ
float ComputeFogVolumeOpticalDepth(ByteAddressBuffer records, uint address, float3 cameraOffset)
{
    const float4 toBoxX = asfloat(records.Load4(address));
    const float4 toBoxY = asfloat(records.Load4(address + 16u));
    const float4 toBoxZ = asfloat(records.Load4(address + 32u));
    const float4 values = asfloat(records.Load4(address + 48u)); // 濃さ、縁のやわらかさ、上への落ち方、箱の底の高さ
    // 線の始まり（カメラ）と終わりを、箱の単位の立方体（-0.5〜0.5）へ移す
    const float4 start = float4(g_cameraPosition, 1.0f);
    const float4 end = float4(g_cameraPosition + cameraOffset, 1.0f);
    const float3 localStart = float3(dot(start, toBoxX), dot(start, toBoxY), dot(start, toBoxZ));
    const float3 localEnd = float3(dot(end, toBoxX), dot(end, toBoxY), dot(end, toBoxZ));
    const float3 localDelta = localEnd - localStart;
    // 面との交わり（線の 0〜1 の割合）。軸に平行な線は、その軸の割り算を大きな値で代える
    const float3 inverseDelta = 1.0f / select(abs(localDelta) > 1.0e-6f, localDelta, 1.0e-6f);
    const float3 t0 = (-0.5f - localStart) * inverseDelta;
    const float3 t1 = (0.5f - localStart) * inverseDelta;
    const float3 tNear = min(t0, t1);
    const float3 tFar = max(t0, t1);
    const float enter = max(max(max(tNear.x, tNear.y), tNear.z), 0.0f);
    const float exit = min(min(min(tFar.x, tFar.y), tFar.z), 1.0f);
    if (exit <= enter)
    {
        return 0.0f;
    }
    // 交わりの真ん中の点で、縁と高さの落ち方を決める
    const float middle = 0.5f * (enter + exit);
    const float3 localMiddle = localStart + localDelta * middle;
    const float3 inside = 0.5f - abs(localMiddle); // 面までの、単位の立方体の中の距離（0〜0.5）
    const float edge = values.y > 0.0f ? saturate(min(min(inside.x, inside.y), inside.z) / (0.5f * values.y)) : 1.0f;
    const float worldMiddleY = g_cameraPosition.y + cameraOffset.y * middle;
    const float height = exp(-values.z * max(worldMiddleY - values.w, 0.0f));
    return values.x * edge * height * (exit - enter) * length(cameraOffset);
}

// カメラから cameraOffset 先までの霧（霧が無ければ、透過 1 と光 0）
SceneFog EvaluateSceneFog(float3 cameraOffset)
{
    float opticalDepth = ComputeHeightFogOpticalDepth(cameraOffset);
    if (g_fogVolumeCount > 0)
    {
        ByteAddressBuffer records = ResourceDescriptorHeap[g_fogVolumeBufferIndex];
        for (uint i = 0; i < g_fogVolumeCount; ++i)
        {
            opticalDepth += ComputeFogVolumeOpticalDepth(records, g_fogVolumeByteOffset + i * FOG_VOLUME_RECORD_STRIDE, cameraOffset);
        }
    }
    SceneFog fog;
    fog.transmittance = exp(-opticalDepth);
    fog.inscatter = g_fogColor * (1.0f - fog.transmittance);
    return fog;
}

#endif // ENGINE_FOG_HLSLI
