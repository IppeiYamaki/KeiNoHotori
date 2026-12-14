// 自動の露出（9e5c）の 2 つの計算シェーダー（AutoExposureCellsCS と AutoExposureAdaptCS）が共有する、定数・資源の番号・式。PostEffectPass が、MSAA を解決した後、
// 合成の前に、視点ごとに 2 回流す。標準の計算のルートシグネチャ（ComputeCommon.hlsli）に従う。
// 決まった値と式は、C++ の Source/Engine/Render/AutoExposure.h と同じ（ComputeAutoExposureTarget と StepAutoExposure は、その写し。式を変えたら、同じコミットで
// 両方を直す）。合成とブルームの抽出が倍率を読む所は PostEffectExposure.hlsli。
#ifndef ENGINE_AUTO_EXPOSURE_HLSLI
#define ENGINE_AUTO_EXPOSURE_HLSLI

#include "ComputeCommon.hlsli"

// C++ の kAutoExposure* と同じ値
static const float AUTO_EXPOSURE_MIDDLE_GRAY = 0.18f;
static const float AUTO_EXPOSURE_MIN_LUMINANCE = 1e-4f;
static const float AUTO_EXPOSURE_MAX_LUMINANCE = 65504.0f;
static const uint AUTO_EXPOSURE_CELL_COUNT_X = 64;
static const uint AUTO_EXPOSURE_CELL_COUNT_Y = 36;
static const uint AUTO_EXPOSURE_CELL_COUNT = AUTO_EXPOSURE_CELL_COUNT_X * AUTO_EXPOSURE_CELL_COUNT_Y;
static const uint AUTO_EXPOSURE_SAMPLES_PER_CELL_SIDE = 4;
static const uint AUTO_EXPOSURE_ADAPT_GROUP_SIZE = 256;
static const uint AUTO_EXPOSURE_SCALE_ELEMENT = 0;
static const uint AUTO_EXPOSURE_AVERAGE_LUMINANCE_ELEMENT = 1;

// 資源の番号（b12）の並び（C++ の PostEffectPass.cpp の kAutoExposure*Slot と同じ）
static const uint AUTO_EXPOSURE_SOURCE_SLOT = 0; // 測る的（Texture2D<float4>。SRV）
static const uint AUTO_EXPOSURE_CELLS_SLOT = 1;  // 枠ごとの明るさの log2 の平均（RWStructuredBuffer<float>。UAV）
static const uint AUTO_EXPOSURE_VALUES_SLOT = 2; // 視点ごとの値（RWStructuredBuffer<float>。UAV。0 番が今の倍率、1 番が平均の明るさ）

// C++ の AutoExposureCB と同じ並びと名前
cbuffer AutoExposureBuffer : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    uint g_autoExposureSourceWidth;  // 測る的の幅（画素）
    uint g_autoExposureSourceHeight; // 測る的の高さ（画素）
    float g_autoExposureDeltaTime;   // 前に合わせてからの時間（秒）
    uint g_autoExposureReset;        // 1 なら、今の倍率を読まずに目標へすぐ合わせる
    float g_autoExposureMinScale;    // 倍率の下限
    float g_autoExposureMaxScale;    // 倍率の上限
    float g_autoExposureSpeedUp;     // 明るくなる（倍率が上がる）速さ。0 ならすぐ合わせる
    float g_autoExposureSpeedDown;   // 暗くなる（倍率が下がる）速さ。0 ならすぐ合わせる
};

// 1 画素の明るさの log2（Rec.709 の重み。下限と上限で守る。NaN の画素は下限として数える）
float ComputeAutoExposureLog2LuminanceCS(float3 color)
{
    const float luminance = dot(color, float3(0.2126f, 0.7152f, 0.0722f));
    const float safeLuminance = isnan(luminance) ? AUTO_EXPOSURE_MIN_LUMINANCE : clamp(luminance, AUTO_EXPOSURE_MIN_LUMINANCE, AUTO_EXPOSURE_MAX_LUMINANCE);
    return log2(safeLuminance);
}

// 平均の明るさの log2 から、目標の倍率（C++ の ComputeAutoExposureTarget）
float ComputeAutoExposureTargetCS(float averageLog2Luminance)
{
    return clamp(AUTO_EXPOSURE_MIDDLE_GRAY / exp2(averageLog2Luminance), g_autoExposureMinScale, g_autoExposureMaxScale);
}

// 今の倍率を目標へ近づけた倍率（C++ の StepAutoExposure）
float StepAutoExposureCS(float current, float target, float deltaTime)
{
    const float speed = target > current ? g_autoExposureSpeedUp : g_autoExposureSpeedDown;
    float result = target;
    if (speed > 0.0f)
    {
        result = current;
        if (deltaTime > 0.0f)
        {
            const float currentLog = log2(current);
            const float targetLog = log2(target);
            const float amount = 1.0f - exp(-speed * deltaTime);
            result = exp2(currentLog + (targetLog - currentLog) * amount);
        }
    }
    return result;
}

#endif // ENGINE_AUTO_EXPOSURE_HLSLI
