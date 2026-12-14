#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "Engine/Utility/Math/Vector3.h"

// 体積の火の色の表（黒体の色。LT12 の plan09/final_photo_fire.md の E3）。D3D12 に触れないので、Tests12 が直に試す。
// 黒体の放射（プランクの式）に、人の目の色の感じ方（CIE 1931 の等色関数を、ガウスの和で近似した式）を掛けて足し、線形の sRGB に直す。

namespace Engine {
    /// @brief 色の表の段の数。
    inline constexpr std::uint32_t kFireVolumeBlackbodyTableSize = 64;
    /// @brief 表の両端の色温度（K。冷めた縁が赤く、熱い芯が白に近い黄。上は F3 の 3,300 K では芯が橙のままだったので、火の F6 の K1 で 5,000 K にした）。
    inline constexpr float kFireVolumeBlackbodyMinKelvin = 1000.0f;
    inline constexpr float kFireVolumeBlackbodyMaxKelvin = 5000.0f;
    /// @brief 煙が炎から受ける照り返しの色温度（K。表の上を替えても、煙の色は F4 で合わせた色のまま）。
    inline constexpr float kFireVolumeSmokeGlowKelvin = 2150.0f;

    namespace FireVolumeBlackbodyDetail {
        /// @brief 左右で幅の違うガウス（等色関数の近似の 1 つの山）。
        [[nodiscard]] inline double PiecewiseGaussian(double wavelengthNm, double center, double widthLeft, double widthRight) {
            const double t = (wavelengthNm - center) / (wavelengthNm < center ? widthLeft : widthRight);
            return std::exp(-0.5 * t * t);
        }

        /// @brief CIE 1931 の等色関数 x̄, ȳ, z̄ の近似（ガウスの和の 1 段の近似）。
        [[nodiscard]] inline std::array<double, 3> ColorMatching(double wavelengthNm) {
            const double x = 1.056 * PiecewiseGaussian(wavelengthNm, 599.8, 37.9, 31.0) + 0.362 * PiecewiseGaussian(wavelengthNm, 442.0, 16.0, 26.7) -
                             0.065 * PiecewiseGaussian(wavelengthNm, 501.1, 20.4, 26.2);
            const double y = 0.821 * PiecewiseGaussian(wavelengthNm, 568.8, 46.9, 40.5) + 0.286 * PiecewiseGaussian(wavelengthNm, 530.9, 16.3, 31.1);
            const double z = 1.217 * PiecewiseGaussian(wavelengthNm, 437.0, 11.8, 36.0) + 0.681 * PiecewiseGaussian(wavelengthNm, 459.0, 26.0, 13.8);
            return { x, y, z };
        }

        /// @brief プランクの式の放射の強さ（定数の倍率は省く。比だけを使う）。
        [[nodiscard]] inline double PlanckRadiance(double wavelengthNm, double kelvin) {
            constexpr double kSecondRadiationConstant = 1.4388e-2; // m·K
            const double wavelength = wavelengthNm * 1.0e-9;
            return 1.0 / (std::pow(wavelength, 5.0) * (std::exp(kSecondRadiationConstant / (wavelength * kelvin)) - 1.0));
        }
    } // namespace FireVolumeBlackbodyDetail

    /// @brief 色温度 kelvin の黒体の色（線形の sRGB。いちばん大きい成分を 1 にした色合いだけ。明るさは含まない。負の成分は 0）。
    /// @param kelvin 色温度（K。有限で 0 より大きいこと。そうでなければ黒）
    [[nodiscard]] inline Vector3 ComputeBlackbodyChromaticity(float kelvin) {
        if (!std::isfinite(kelvin) || kelvin <= 0.0f) {
            return Vector3(0.0f, 0.0f, 0.0f);
        }
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        // 380〜780 nm を 5 nm ごとに足す
        for (double wavelengthNm = 380.0; wavelengthNm <= 780.0; wavelengthNm += 5.0) {
            const double radiance = FireVolumeBlackbodyDetail::PlanckRadiance(wavelengthNm, kelvin);
            const std::array<double, 3> matching = FireVolumeBlackbodyDetail::ColorMatching(wavelengthNm);
            x += radiance * matching[0];
            y += radiance * matching[1];
            z += radiance * matching[2];
        }
        // XYZ → 線形の sRGB（D65）
        const double r = std::max(0.0, 3.2406 * x - 1.5372 * y - 0.4986 * z);
        const double g = std::max(0.0, -0.9689 * x + 1.8758 * y + 0.0415 * z);
        const double b = std::max(0.0, 0.0557 * x - 0.2040 * y + 1.0570 * z);
        const double largest = std::max({ r, g, b });
        if (!(largest > 0.0) || !std::isfinite(largest)) {
            return Vector3(0.0f, 0.0f, 0.0f);
        }
        return Vector3(static_cast<float>(r / largest), static_cast<float>(g / largest), static_cast<float>(b / largest));
    }

    /// @brief 表の段 index の色温度（両端を含めて等間隔）。
    [[nodiscard]] inline float GetFireVolumeBlackbodyKelvin(std::size_t index) {
        const float t = static_cast<float>(std::min<std::size_t>(index, kFireVolumeBlackbodyTableSize - 1)) / static_cast<float>(kFireVolumeBlackbodyTableSize - 1);
        return kFireVolumeBlackbodyMinKelvin + (kFireVolumeBlackbodyMaxKelvin - kFireVolumeBlackbodyMinKelvin) * t;
    }

    /// @brief 色の表（段 0 が kFireVolumeBlackbodyMinKelvin、最後が kFireVolumeBlackbodyMaxKelvin。xyz が色合い、w は 1）。
    [[nodiscard]] inline std::array<std::array<float, 4>, kFireVolumeBlackbodyTableSize> MakeFireVolumeBlackbodyTable() {
        std::array<std::array<float, 4>, kFireVolumeBlackbodyTableSize> table{};
        for (std::size_t i = 0; i < table.size(); ++i) {
            const Vector3 color = ComputeBlackbodyChromaticity(GetFireVolumeBlackbodyKelvin(i));
            table[i] = { color.x, color.y, color.z, 1.0f };
        }
        return table;
    }
} // namespace Engine
