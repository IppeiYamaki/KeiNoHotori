#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

/// @brief 谷の決まった乱数とノイズ（地形の塗り分けと、森の置き方が同じ模様を使うための値。D3D12 に触れない CPU の値）。
namespace ValleyNoise {
    /// @brief 平らな所の苔の島の模様の大きさ（m。地形の塗り分けの s1-3）。
    inline constexpr float kMossScale = 9.0f;
    /// @brief 土と濃い苔の細かい模様の大きさ（m）。
    inline constexpr float kDetailScale = 5.0f;
    /// @brief 苔の島の模様の種（地形の塗り分けと同じ）。
    inline constexpr std::uint32_t kMossSeed = 1u;
    /// @brief 細かい模様の種（地形の塗り分けと同じ）。
    inline constexpr std::uint32_t kDetailSeed = 2u;

    /// @brief a から b の間で 0 から 1 へなめらかに変わる値（a > b でもよい）。
    [[nodiscard]] inline float SmoothStep(float a, float b, float value) {
        const float t = std::clamp((value - a) / (b - a), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    /// @brief 格子の点の決まった乱数（0〜1）。
    [[nodiscard]] inline float HashLattice(std::int32_t x, std::int32_t z, std::uint32_t seed) {
        std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8DA6B343u ^ static_cast<std::uint32_t>(z) * 0xD8163841u ^ seed * 0xCB1AB31Fu;
        h ^= h >> 13;
        h *= 0x85EBCA6Bu;
        h ^= h >> 16;
        return static_cast<float>(h & 0xFFFFFFu) / 16777215.0f;
    }

    /// @brief なめらかな値のノイズ（0〜1。2 つの大きさを重ねる）。
    [[nodiscard]] inline float ValueNoise(float x, float z, float scale, std::uint32_t seed) {
        float sum = 0.0f;
        float weight = 0.0f;
        float amplitude = 1.0f;
        for (int octave = 0; octave < 2; ++octave) {
            const float fx = x / scale;
            const float fz = z / scale;
            const auto ix = static_cast<std::int32_t>(std::floor(fx));
            const auto iz = static_cast<std::int32_t>(std::floor(fz));
            const float tx = SmoothStep(0.0f, 1.0f, fx - static_cast<float>(ix));
            const float tz = SmoothStep(0.0f, 1.0f, fz - static_cast<float>(iz));
            const float a = HashLattice(ix, iz, seed + static_cast<std::uint32_t>(octave));
            const float b = HashLattice(ix + 1, iz, seed + static_cast<std::uint32_t>(octave));
            const float c = HashLattice(ix, iz + 1, seed + static_cast<std::uint32_t>(octave));
            const float d = HashLattice(ix + 1, iz + 1, seed + static_cast<std::uint32_t>(octave));
            sum += amplitude * ((a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * tz);
            weight += amplitude;
            amplitude *= 0.5f;
            scale *= 0.45f;
        }
        return sum / weight;
    }
} // namespace ValleyNoise
