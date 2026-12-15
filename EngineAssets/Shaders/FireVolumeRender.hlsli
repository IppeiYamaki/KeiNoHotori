// 体積の火を描く計算シェーダー（深度の写しとレイマーチ。FireVolumePass）の共通の定義。定数は C++ の
// Source/Engine/Graphics/FireVolume/FireVolumeSettings.h の FireVolumeRenderCB と同じ並び。資源の番号（b12）の並びは FireVolumePass.cpp の kRenderSlot* と同じ。
// どちらかを変えたら、同じコミットでもう一方も直す。
#ifndef FIRE_VOLUME_RENDER_HLSLI
#define FIRE_VOLUME_RENDER_HLSLI

#pragma pack_matrix(row_major)

#include "ComputeCommon.hlsli"

// 1 つの群のスレッドの数（2D。C++ の kRenderGroupSize と同じ）
#define FIRE_RENDER_GROUP_SIZE 8

// 格子の 1 マスの大きさ（m。C++ の kFireVolumeCellSize と同じ）
static const float FIRE_RENDER_CELL_SIZE = 0.025f;

// 色の表の段の数（C++ の kFireVolumeBlackbodyTableSize と同じ）
#define FIRE_BLACKBODY_TABLE_SIZE 64

static const uint FIRE_RENDER_SLOT_SCENE_DEPTH = 0; // 場面の深度（SRV。R24_UNORM_X8。NON_PIXEL_SHADER_RESOURCE）
static const uint FIRE_RENDER_SLOT_DISTANCE = 1;    // 全解像度のカメラからの距離（深度の写しは UAV、レイマーチは SRV）
static const uint FIRE_RENDER_SLOT_SCALARS = 2;     // R 温度、G 燃料、B 煙（SRV。3D）
static const uint FIRE_RENDER_SLOT_OUTPUT = 3;      // 半分の解像度の火の光と透過（UAV。rgb は足す光、a は後ろが透ける割合）
static const uint FIRE_RENDER_SLOT_HALF_DISTANCE = 4; // 半分の解像度の距離（UAV。戻す PS が画素の距離と比べる）
static const uint FIRE_RENDER_SLOT_PREVIOUS_SCALARS = 5; // 1 つ前の刻みの R 温度、G 燃料、B 煙（SRV。3D。刻みの間を混ぜる）
static const uint FIRE_RENDER_SLOT_BLUE_NOISE = 6;       // 青いノイズの表（SRV。StructuredBuffer<float>。FIRE_BLUE_NOISE_SIZE の 2 乗）

// 青いノイズの表の 1 辺（C++ の kFireVolumeBlueNoiseSize と同じ）
#define FIRE_BLUE_NOISE_SIZE 64

// 空（深度 1）の距離（遠い所。戻すときに、近い深度の点を重くする比べに使う。半分の解像度の的は 16 ビットの浮動小数なので、その最大 65504 より小さくする）
static const float FIRE_FAR_DISTANCE = 60000.0f;

cbuffer FireVolumeRender : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    float4x4 g_fireInverseViewProjection;
    float3 g_fireCameraPosition;
    float g_fireBrightness;
    float3 g_fireBoxMin;
    float g_fireTemperatureMin;
    float3 g_fireBoxSize;
    float g_fireTemperatureMax;
    uint2 g_fireFullSize;
    uint2 g_fireHalfSize;
    uint g_fireMarchSteps;
    float g_fireSmokeDensity;
    float g_fireCoreBoost;
    float g_fireSmokeGlowHeat;
    float3 g_fireSmokeColor;
    float g_fireSmokeGlow;
    float g_fireStepBlend;   // 前の刻みの場と今の場を混ぜる割合（1 で今の場だけ）
    uint g_fireBlendScalars; // 前の場を混ぜるか（0 か 1）
    uint g_fireBlueNoise;    // 歩きの始めのずらしに青いノイズの表を使うか（0 か 1）
    uint g_firePadding;
    float4 g_fireBlackbody[FIRE_BLACKBODY_TABLE_SIZE];
};

SamplerState g_fireRenderLinearClamp : register(s1);

// 全解像度の画素の位置（画素の中心は +0.5）から、カメラからの光線の向きを作る（長さ 1）
float3 MakeFireRayDirection(float2 pixelCenter)
{
    const float2 uv = pixelCenter / float2(g_fireFullSize);
    // UV (0, 0) が左上（クリップの (-1, 1)）で、v は下へ増える（FullScreenVS と同じ向き）
    // 奥行きは近と遠の間のどこでも向きは同じ（遠の面が無限遠の射影でも割れないように 0.5 にする）
    const float4 clip = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.5f, 1.0f);
    const float4 world = mul(clip, g_fireInverseViewProjection);
    return normalize(world.xyz / world.w - g_fireCameraPosition);
}

#endif // FIRE_VOLUME_RENDER_HLSLI
