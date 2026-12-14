// 体積の火の計算シェーダーの共通の定義（FireVolumePass）。定数は C++ の Source/Engine/Graphics/FireVolume/FireVolumeSettings.h の FireVolumeStepCB と同じ並び。
// 資源の番号（b12）の並びは FireVolumePass.cpp の kSlot* と同じ。どちらかを変えたら、同じコミットでもう一方も直す。
#ifndef FIRE_VOLUME_COMMON_HLSLI
#define FIRE_VOLUME_COMMON_HLSLI

#include "ComputeCommon.hlsli"

// 1 つの群のスレッドの数（C++ の kGroupSize と同じ）
#define FIRE_GROUP_SIZE 8

// 薪の数の上限（C++ の kFireVolumeMaxLogs と同じ）
#define FIRE_MAX_LOGS 10

// 薪の無い所の距離（薪が 1 本も無いときも、この値）
static const float FIRE_NO_LOG_DISTANCE = 1.0e3f;

static const uint FIRE_SLOT_VELOCITY = 0;   // 速度（SRV）
static const uint FIRE_SLOT_SCALARS = 1;    // R 温度、G 燃料、B 煙（SRV）
static const uint FIRE_SLOT_OUTPUT = 2;     // 書く先（UAV）
static const uint FIRE_SLOT_CURL = 3;       // 渦（SRV）
static const uint FIRE_SLOT_PRESSURE = 4;   // 圧力（解くときは UAV、速度を直すときは SRV）
static const uint FIRE_SLOT_DIVERGENCE = 5; // 発散（SRV）
static const uint FIRE_SLOT_COLOR = 6;      // 赤黒の色（資源の番号ではなく 0 か 1 の値）

cbuffer FireVolumeStep : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    uint3 g_fireGridSize;
    float g_fireCellSize;
    float3 g_fireWind;
    float g_fireDeltaTime;
    float3 g_fireSourceCenter;
    float g_fireTime;
    float3 g_fireSourceRadius;
    float g_fireFuelRate;
    float g_fireBurnRate;
    float g_fireHeatRelease;
    float g_fireCooling;
    float g_fireBuoyancy;
    float g_fireVorticity;
    float g_fireVelocityDamping;
    float g_fireSmokeYield;
    float g_fireExpansion;
    uint g_fireLogCount;
    float g_fireFuelShell;
    float g_fireNoiseScale;
    float g_fireNoiseSpeed;
    float4 g_fireLogStart[FIRE_MAX_LOGS]; // xyz 端、w 半径
    float4 g_fireLogEnd[FIRE_MAX_LOGS];   // xyz もう一方の端
};

SamplerState g_fireLinearClamp : register(s1);

// 格子の外の番号を、いちばん近いマスに収める
int3 ClampFireCell(int3 cell)
{
    return clamp(cell, int3(0, 0, 0), int3(g_fireGridSize) - 1);
}

// マスの中心の UV
float3 FireCellToUv(uint3 cell)
{
    return (float3(cell) + 0.5f) / float3(g_fireGridSize);
}

// 速度で 1 刻み戻った所の UV
float3 FireBacktraceUv(uint3 cell, float3 velocity)
{
    return FireCellToUv(cell) - velocity * g_fireDeltaTime / (float3(g_fireGridSize) * g_fireCellSize);
}

// 箱の中の位置（m。箱の角から）から、いちばん近い薪の表までの距離（中は負）
float FireLogDistance(float3 position)
{
    float distance = FIRE_NO_LOG_DISTANCE;
    for (uint i = 0; i < g_fireLogCount; ++i)
    {
        const float3 a = g_fireLogStart[i].xyz;
        const float3 ab = g_fireLogEnd[i].xyz - a;
        const float t = saturate(dot(position - a, ab) / max(dot(ab, ab), 1.0e-6f));
        distance = min(distance, length(position - (a + ab * t)) - g_fireLogStart[i].w);
    }
    return distance;
}

// マスの中心が薪の中か
bool IsFireCellInLog(uint3 cell)
{
    return g_fireLogCount > 0 && FireLogDistance((float3(cell) + 0.5f) * g_fireCellSize) < 0.0f;
}

// 3D の値のノイズ（0〜1。格子の角の乱れを滑らかにつなぐ）
float HashFire(float3 p)
{
    p = frac(p * 0.3183099f + 0.1f);
    p *= 17.0f;
    return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float ValueNoiseFire(float3 p)
{
    const float3 cell = floor(p);
    const float3 f = frac(p);
    const float3 u = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(lerp(HashFire(cell + float3(0, 0, 0)), HashFire(cell + float3(1, 0, 0)), u.x),
                     lerp(HashFire(cell + float3(0, 1, 0)), HashFire(cell + float3(1, 1, 0)), u.x), u.y),
                lerp(lerp(HashFire(cell + float3(0, 0, 1)), HashFire(cell + float3(1, 0, 1)), u.x),
                     lerp(HashFire(cell + float3(0, 1, 1)), HashFire(cell + float3(1, 1, 1)), u.x), u.y), u.z);
}

// NaN と無限を 0 にする（計算が壊れても、格子全体へ広がらないように）
float3 SanitizeFire(float3 value)
{
    return (all(value == value) && all(abs(value) < 1.0e4f)) ? value : float3(0.0f, 0.0f, 0.0f);
}

#endif // FIRE_VOLUME_COMMON_HLSLI
