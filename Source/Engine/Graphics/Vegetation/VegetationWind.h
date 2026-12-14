#pragma once

#include <cstdint>
#include <vector>

#include "Engine/Utility/Math/Vector2.h"

namespace Engine {
    /// @brief 流れるノイズの絵の 1 辺の画素の数（VegetationPass が起動時に作る。左右と上下がつながる）。
    inline constexpr std::uint32_t kVegetationWindNoiseSize = 64;
    /// @brief 流れるノイズの絵の 1 周期の長さ（m。VegetationWind.hlsli の VEGETATION_WIND_NOISE_PERIOD と同じ値）。
    inline constexpr float kVegetationWindNoisePeriod = 48.0f;

    /// @brief 草木の風の値（VegetationComponent が持ち、毎フレーム描画の要求に載せる。9e2n の b③ の風。天気の持ち主（R）が来るまでは、ゲームが直に置く）。
    struct VegetationWindSettings final {
        Vector2 m_direction = Vector2(0.8f, 0.6f); ///< 吹いていく向き（GameObject のローカルの xz。長さ 1）
        float m_strength = 0.4f;                   ///< 強さ（0 で止まる。試作の 0〜1 の値。1 を超えてもよい。既定はそよ風）
        float m_speed = 3.0f;                      ///< 流れるノイズ（風の波）が渡る速さ（m/秒。0 以上）
    };

    /// @brief 風の値を、使える形に直す（向きは長さ 1 に直し、長さが 0 か有限でなければ前の向きのまま。強さと速さは 0 以上の有限に収め、NaN は 0）。
    [[nodiscard]] VegetationWindSettings SanitizeVegetationWindSettings(const VegetationWindSettings& value, const Vector2& previousDirection);

    /// @brief 流れるノイズのずらしを deltaTime 秒だけ進める（向き × 速さ × 秒を足し、1 周期で巻き戻す。絵が周期でつながるので、模様は跳ばない。
    ///        積み重ねなので、速さを変えても模様が跳ばない）。deltaTime が負か有限でなければ進めない。
    [[nodiscard]] Vector2 AdvanceVegetationWindFlow(const Vector2& flow, const VegetationWindSettings& wind, float deltaTime);

    /// @brief 風で揺れる分だけ、1 本を包む球を広げる量（m。カリングで揺れた先が切れないように）。
    /// @param boundingRadius 大きさ 1 の 1 本を包む球の半径（m）
    /// @param strength       風の強さ
    /// @param bend           木でない型の曲がりの倍率（木の型は使わない）
    /// @param isTree         木の型（風の重みの流れを持つ形）か
    [[nodiscard]] float ComputeVegetationWindMargin(float boundingRadius, float strength, float bend, bool isTree);

    /// @brief 流れるノイズの絵を作る（kVegetationWindNoiseSize の 2 乗の RGBA8。R は 2 つの細かさを重ねた値のノイズ（0〜255）、ほかは 0 と 255）。
    ///        格子の値は自作の乱数で、左右と上下がつながる（端の格子は向かいの端と同じ値）。同じ seed なら同じ物。
    [[nodiscard]] std::vector<std::uint8_t> BuildVegetationWindNoise(std::uint32_t seed);
} // namespace Engine
