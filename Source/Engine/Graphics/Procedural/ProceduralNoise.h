#pragma once

#include <cmath>
#include <cstdint>

#include "Engine/Graphics/Procedural/ProceduralRandom.h"

namespace Engine {
    /// @brief 手続きの形の 3D のノイズ（自作の値のノイズ。9 の段の 9e2n の続きの岩 R1）。
    /// @note  格子の点ごとに、種と点の番号を ProceduralRandom::Hash で混ぜた −1〜1 の値を置き、5 次の滑らかな補間でつなぐ。
    ///        整数の混ぜと double の計算だけなので、同じ種と位置なら、どの PC・どのコンパイラーでも同じ値になる。D3D12 に触れない。
    namespace ProceduralNoise {
        /// @brief 格子の点 (x, y, z) の値（−1 以上 1 未満）。
        [[nodiscard]] inline double LatticeValue(std::uint32_t seed, std::int64_t x, std::int64_t y, std::int64_t z) {
            std::uint32_t hash = ProceduralRandom::Hash(seed ^ 0x6C8E9CF5u);
            hash = ProceduralRandom::Hash(hash + static_cast<std::uint32_t>(x));
            hash = ProceduralRandom::Hash(hash + static_cast<std::uint32_t>(y));
            hash = ProceduralRandom::Hash(hash + static_cast<std::uint32_t>(z));
            return static_cast<double>(hash >> 8u) * (2.0 / 16777216.0) - 1.0;
        }

        /// @brief 5 次の滑らかな補間の重み（6t^5 − 15t^4 + 10t^3。端で 1 階と 2 階の微分が 0）。
        [[nodiscard]] constexpr double Fade(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

        /// @brief 値のノイズ（−1〜1）。格子の間隔は 1。
        [[nodiscard]] inline double SampleValue(std::uint32_t seed, double x, double y, double z) {
            const double floorX = std::floor(x);
            const double floorY = std::floor(y);
            const double floorZ = std::floor(z);
            const auto ix = static_cast<std::int64_t>(floorX);
            const auto iy = static_cast<std::int64_t>(floorY);
            const auto iz = static_cast<std::int64_t>(floorZ);
            const double fx = Fade(x - floorX);
            const double fy = Fade(y - floorY);
            const double fz = Fade(z - floorZ);
            const auto lerp = [](double a, double b, double t) { return a + (b - a) * t; };
            const auto edge = [&](std::int64_t dy, std::int64_t dz) { return lerp(LatticeValue(seed, ix, iy + dy, iz + dz), LatticeValue(seed, ix + 1, iy + dy, iz + dz), fx); };
            return lerp(lerp(edge(0, 0), edge(1, 0), fy), lerp(edge(0, 1), edge(1, 1), fy), fz);
        }

        /// @brief 値のノイズを octaves 回重ねた値（周波数は 1 回ごとに 2 倍、強さは半分。強さの和で割るので −1〜1）。
        /// @param octaves 重ねる回数（1 以上。0 なら 0 を返す）
        [[nodiscard]] inline double SampleFractal(std::uint32_t seed, double x, double y, double z, std::uint32_t octaves) {
            double sum = 0.0;
            double amplitude = 1.0;
            double amplitudeSum = 0.0;
            double frequency = 1.0;
            for (std::uint32_t octave = 0; octave < octaves; ++octave) {
                sum += amplitude * SampleValue(seed + octave * 0x9E3779B9u, x * frequency, y * frequency, z * frequency);
                amplitudeSum += amplitude;
                amplitude *= 0.5;
                frequency *= 2.0;
            }
            return amplitudeSum > 0.0 ? sum / amplitudeSum : 0.0;
        }
    } // namespace ProceduralNoise
} // namespace Engine
