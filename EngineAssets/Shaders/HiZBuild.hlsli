// 深度の山（Hi-Z）を作る計算シェーダーの共通の部分（DOD-2 の ⑦。Render/HiZPass が流す）。決まりは C++ の Source/Engine/Graphics/HiZOcclusion.h の頭と同じ
// （CPU の写しは TryBuildHiZCpuPyramid）。段 0 は HiZBuildDepthCS.hlsl（1 サンプル）と HiZBuildDepthMsaaCS.hlsl（多重サンプル）、段 1 からは HiZDownsampleCS.hlsl。
// 標準の計算のルートシグネチャ（ComputeCommon.hlsli）に従う。
#ifndef ENGINE_HIZ_BUILD_HLSLI
#define ENGINE_HIZ_BUILD_HLSLI

#include "ComputeCommon.hlsli"

// 1 つの群のスレッドの数（一辺。C++ の HiZPass.cpp の kBuildGroupSize と同じ）
static const uint HIZ_BUILD_GROUP_SIZE = 8;
// 資源の番号（b12）の並び（C++ の HiZPass.cpp の kSource*Slot・kTargetSlot と同じ）
static const uint HIZ_BUILD_SOURCE_SLOT = 0; // 読む物（段 0 は場面の深度の SRV、段 1 からは前の段の UAV）
static const uint HIZ_BUILD_TARGET_SLOT = 1; // 書く段の UAV
// 画面の外の値（C++ の kHiZFarDepth）
static const float HIZ_BUILD_FAR_DEPTH = 1.0f;

// C++ の HiZBuildCB と同じ並び
cbuffer HiZBuildBuffer : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    uint2 g_hiZSourceSize;  // 読む物の大きさ（段 0 は画面、段 1 からは前の段）
    uint2 g_hiZTargetSize;  // 書く段の大きさ
    uint g_hiZSampleCount;  // 場面の深度のサンプルの数（段 0 の多重サンプルの版だけが読む）
    uint3 g_hiZPadding;
};

#endif // ENGINE_HIZ_BUILD_HLSLI
