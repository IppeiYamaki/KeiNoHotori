#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Engine {
    /// @brief 自動の露出（9e5c）の決まった値と、合わせる式。GPU の式は EngineAssets/Shaders/AutoExposure.hlsli にあり、ここはその写し（Tests12 が式を確かめる。
    ///        式を変えたら、同じコミットで両方を直す）。
    /// @note  測る物は、PostEffectPass が読む入力（MSAA を解決した HDR の場面の色）。画面を kAutoExposureCellCountX × kAutoExposureCellCountY の枠に分け、
    ///        枠の中を kAutoExposureSamplesPerCellSide × kAutoExposureSamplesPerCellSide の点で読んで、明るさ（Rec.709 の重み）の log2 を平均する。
    ///        枠ごとの平均（AutoExposureCellsCS）を、もう 1 回の計算（AutoExposureAdaptCS）で全部の枠の平均にして、目標の倍率を出し、今の倍率を近づける。

    /// @brief 目標の明るさ（写真の 18 % の中間の灰色）。目標の倍率 = これ ÷ 平均の明るさ。
    inline constexpr float kAutoExposureMiddleGray = 0.18f;
    /// @brief 明るさの下限（0 の画素の log2 を守る。これより暗い画素は、この明るさとして数える）。
    inline constexpr float kAutoExposureMinLuminance = 1e-4f;
    /// @brief 明るさの上限（無限の画素を、この明るさとして数える。half の最大）。
    inline constexpr float kAutoExposureMaxLuminance = 65504.0f;
    /// @brief 枠の数（横と縦）と、枠 1 つの点の数（1 辺）。
    inline constexpr std::uint32_t kAutoExposureCellCountX = 64;
    inline constexpr std::uint32_t kAutoExposureCellCountY = 36;
    inline constexpr std::uint32_t kAutoExposureCellCount = kAutoExposureCellCountX * kAutoExposureCellCountY;
    inline constexpr std::uint32_t kAutoExposureSamplesPerCellSide = 4;
    /// @brief 全部の枠を足す計算（AutoExposureAdaptCS）の、1 つの群のスレッドの数。
    inline constexpr std::uint32_t kAutoExposureAdaptGroupSize = 256;
    /// @brief 視点ごとの値のバッファの要素（float）の並び: 0 番が今の倍率、1 番が平均の明るさ（Debug の窓の表示用）。
    inline constexpr std::uint32_t kAutoExposureScaleElement = 0;
    inline constexpr std::uint32_t kAutoExposureAverageLuminanceElement = 1;
    inline constexpr std::uint32_t kAutoExposureValueCount = 4;

    /// @brief 既定の値（CameraComponent と PostEffectSettings の既定）。倍率の上限と下限は ±3 段、速さは 1 秒あたりの、log2 の差を縮める割合。
    inline constexpr float kDefaultAutoExposureMinScale = 0.125f;
    inline constexpr float kDefaultAutoExposureMaxScale = 8.0f;
    inline constexpr float kDefaultAutoExposureSpeedUp = 3.0f;
    inline constexpr float kDefaultAutoExposureSpeedDown = 1.0f;

    /// @brief 枠ごとと全体の計算の定数（b11。AutoExposure.hlsli の AutoExposureBuffer と同じ並び）。
    struct AutoExposureCB {
        std::uint32_t g_autoExposureSourceWidth = 0;  ///< 測る的の幅（画素）
        std::uint32_t g_autoExposureSourceHeight = 0; ///< 測る的の高さ（画素）
        float g_autoExposureDeltaTime = 0.0f;         ///< 前に合わせてからの時間（秒）
        std::uint32_t g_autoExposureReset = 0;        ///< 1 なら、今の倍率を読まずに目標へすぐ合わせる（on にした最初のフレーム、視点を描かなかったフレームの後）
        float g_autoExposureMinScale = 0.0f;          ///< 倍率の下限
        float g_autoExposureMaxScale = 0.0f;          ///< 倍率の上限
        float g_autoExposureSpeedUp = 0.0f;           ///< 明るくなる（倍率が上がる）速さ。0 ならすぐ合わせる
        float g_autoExposureSpeedDown = 0.0f;         ///< 暗くなる（倍率が下がる）速さ。0 ならすぐ合わせる
    };
    static_assert(sizeof(AutoExposureCB) == 32, "AutoExposure.hlsli's AutoExposureBuffer must be updated together.");

    /// @brief 平均の明るさの log2 から、目標の倍率（中間の灰色 ÷ 平均の明るさを、上限と下限で切った物）。
    [[nodiscard]] inline float ComputeAutoExposureTarget(float averageLog2Luminance, float minScale, float maxScale) {
        const float averageLuminance = std::exp2(averageLog2Luminance);
        return std::clamp(kAutoExposureMiddleGray / averageLuminance, minScale, maxScale);
    }

    /// @brief 今の倍率 current を目標 target へ、時間 deltaTime だけ近づけた倍率（log2 の差を、1 秒あたり速さの割合で指数に縮める）。
    ///        倍率が上がる向きは speedUp、下がる向きは speedDown。速さが 0 以下なら目標をそのまま返す。時間が 0 以下なら動かない。
    [[nodiscard]] inline float StepAutoExposure(float current, float target, float deltaTime, float speedUp, float speedDown) {
        const float speed = target > current ? speedUp : speedDown;
        if (speed <= 0.0f) {
            return target;
        }
        if (deltaTime <= 0.0f) {
            return current;
        }
        const float currentLog = std::log2(current);
        const float targetLog = std::log2(target);
        const float amount = 1.0f - std::exp(-speed * deltaTime);
        return std::exp2(currentLog + (targetLog - currentLog) * amount);
    }
} // namespace Engine
