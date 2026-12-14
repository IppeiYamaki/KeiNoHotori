#include "Game/Camp/CampFireTextures.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <thread>
#include <vector>

#include "Engine/Graphics/Texture.h"

// FW12 の撮影用の Scene（Game/Photo/PhotoSurfaceTextures.cpp）の、たき火の絵の作り方を写した物（拠点のたき火。2026-11-26。レーン F）。
namespace {
    [[nodiscard]] float Saturate(float value) { return std::clamp(value, 0.0f, 1.0f); }

    [[nodiscard]] float Smoothstep(float edge0, float edge1, float x) {
        const float t = Saturate((x - edge0) / (edge1 - edge0));
        return t * t * (3.0f - 2.0f * t);
    }

    [[nodiscard]] float Mix(float a, float b, float t) { return a + (b - a) * t; }


    /// @brief 格子点の値（0〜1）。
    [[nodiscard]] float Hash(std::int32_t x, std::int32_t y, std::uint32_t seed) {
        std::uint32_t h = static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u ^ seed * 83492791u;
        h ^= h >> 13;
        h *= 1274126177u;
        h ^= h >> 16;
        return static_cast<float>(h & 0xFFFFFFu) / 16777215.0f;
    }

    [[nodiscard]] std::int32_t Wrap(std::int32_t value, std::int32_t period) {
        const std::int32_t rest = value % period;
        return rest < 0 ? rest + period : rest;
    }

    /// @brief 周期 (periodX, periodY) で繰り返す値のノイズ（u と v は 0〜1 で 1 周）。
    [[nodiscard]] float ValueNoise(float u, float v, std::int32_t periodX, std::int32_t periodY, std::uint32_t seed) {
        const float x = u * static_cast<float>(periodX);
        const float y = v * static_cast<float>(periodY);
        const auto ix = static_cast<std::int32_t>(std::floor(x));
        const auto iy = static_cast<std::int32_t>(std::floor(y));
        const float fx = x - static_cast<float>(ix);
        const float fy = y - static_cast<float>(iy);
        const float sx = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
        const float sy = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);
        const std::int32_t x0 = Wrap(ix, periodX);
        const std::int32_t x1 = Wrap(ix + 1, periodX);
        const std::int32_t y0 = Wrap(iy, periodY);
        const std::int32_t y1 = Wrap(iy + 1, periodY);
        return Mix(Mix(Hash(x0, y0, seed), Hash(x1, y0, seed), sx), Mix(Hash(x0, y1, seed), Hash(x1, y1, seed), sx), sy);
    }

    /// @brief 周期のあるノイズを重ねる（0〜1）。
    [[nodiscard]] float Fbm(float u, float v, std::int32_t periodX, std::int32_t periodY, int octaves, std::uint32_t seed) {
        float sum = 0.0f;
        float amplitude = 0.5f;
        float total = 0.0f;
        for (int octave = 0; octave < octaves; ++octave) {
            sum += ValueNoise(u, v, periodX << octave, periodY << octave, seed + static_cast<std::uint32_t>(octave)) * amplitude;
            total += amplitude;
            amplitude *= 0.5f;
        }
        return sum / total;
    }

    /// @brief 周期のあるセルノイズの答え。
    struct CellResult final {
        float m_first = 8.0f;  ///< いちばん近い点までの距離（セルの単位）
        float m_second = 8.0f; ///< 2 番目に近い点までの距離
        float m_random = 0.0f; ///< いちばん近い点のセルの値（0〜1）
        float m_random2 = 0.0f; ///< 同じセルの、別の値（0〜1）
    };

    [[nodiscard]] CellResult CellNoise(float u, float v, std::int32_t periodX, std::int32_t periodY, std::uint32_t seed) {
        const float x = u * static_cast<float>(periodX);
        const float y = v * static_cast<float>(periodY);
        const auto ix = static_cast<std::int32_t>(std::floor(x));
        const auto iy = static_cast<std::int32_t>(std::floor(y));
        CellResult result;
        for (std::int32_t dy = -1; dy <= 1; ++dy) {
            for (std::int32_t dx = -1; dx <= 1; ++dx) {
                const std::int32_t cellX = Wrap(ix + dx, periodX);
                const std::int32_t cellY = Wrap(iy + dy, periodY);
                const float px = static_cast<float>(ix + dx) + Hash(cellX, cellY, seed) - x;
                const float py = static_cast<float>(iy + dy) + Hash(cellX, cellY, seed + 1u) - y;
                const float distance = std::sqrt(px * px + py * py);
                if (distance < result.m_first) {
                    result.m_second = result.m_first;
                    result.m_first = distance;
                    result.m_random = Hash(cellX, cellY, seed + 2u);
                    result.m_random2 = Hash(cellX, cellY, seed + 3u);
                }
                else if (distance < result.m_second) {
                    result.m_second = distance;
                }
            }
        }
        return result;
    }

    /// @brief 行を、スレッドに分けて処理する。
    void ForEachRow(std::uint32_t rowCount, const std::function<void(std::uint32_t)>& body) {
        const std::uint32_t threadCount = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
        std::vector<std::thread> threads;
        threads.reserve(threadCount);
        for (std::uint32_t index = 0; index < threadCount; ++index) {
            threads.emplace_back([=, &body] {
                const std::uint32_t first = rowCount * index / threadCount;
                const std::uint32_t last = rowCount * (index + 1) / threadCount;
                for (std::uint32_t row = first; row < last; ++row) {
                    body(row);
                }
            });
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
    }


    [[nodiscard]] std::uint8_t ToByte(float value) { return static_cast<std::uint8_t>(Saturate(value) * 255.0f + 0.5f); }
} // namespace

std::optional<CampFireTextures> TryCreateCampFireTextures(Engine::GraphicsDevice& device) {
    constexpr std::uint32_t kEmberSize = 512;
    CampFireTextures textures;
    // 熾き: 炭の塊の割れ目と、ところどころの赤い所が光る
    const std::size_t emberBytes = static_cast<std::size_t>(kEmberSize) * kEmberSize * 4;
    std::vector<std::uint8_t> basePixels(emberBytes);
    std::vector<std::uint8_t> glowPixels(emberBytes);
    ForEachRow(kEmberSize, [&](std::uint32_t row) {
        const float v = (static_cast<float>(row) + 0.5f) / static_cast<float>(kEmberSize);
        for (std::uint32_t column = 0; column < kEmberSize; ++column) {
            const float u = (static_cast<float>(column) + 0.5f) / static_cast<float>(kEmberSize);
            const CellResult cells = CellNoise(u, v, 15, 15, 811);
            const float crack = 1.0f - Smoothstep(0.0f, 0.13f, cells.m_second - cells.m_first);
            const float patch = Smoothstep(0.5f, 0.72f, Fbm(u, v, 5, 5, 4, 821));
            const float glow = Saturate(patch * (0.2f + 0.8f * cells.m_random * cells.m_random) * (1.0f - 0.75f * crack)); // 炭の塊ごとにまだらに光り、すき間は暗い
            const float coal = 0.05f + 0.09f * cells.m_random + 0.05f * Fbm(u, v, 40, 40, 2, 831);
            const std::size_t index = (static_cast<std::size_t>(row) * kEmberSize + column) * 4;
            basePixels[index] = ToByte(coal * 1.05f);
            basePixels[index + 1] = ToByte(coal);
            basePixels[index + 2] = ToByte(coal * 0.95f);
            basePixels[index + 3] = 255;
            glowPixels[index] = ToByte(glow);
            glowPixels[index + 1] = ToByte(glow);
            glowPixels[index + 2] = ToByte(glow);
            glowPixels[index + 3] = 255;
        }
    });
    textures.m_emberBaseColor = std::make_shared<Engine::Texture>();
    textures.m_emberEmissive = std::make_shared<Engine::Texture>();
    if (!textures.m_emberBaseColor->Create(device, kEmberSize, kEmberSize, basePixels, true, L"CampEmberBaseColor", Engine::TextureColorSpace::Color) ||
        !textures.m_emberEmissive->Create(device, kEmberSize, kEmberSize, glowPixels, true, L"CampEmberEmissive", Engine::TextureColorSpace::Color)) {
        return std::nullopt;
    }

    // 焦げた薪（火の F4 の H2）: u は周り、v は長さ（円柱の側面は上の端が v = 0）。上の端（火の中へ向ける端）ほど黒い炭で、炭の塊の割れ目が赤く光る。
    // 下の端（外の端）へ向かって、焦げが薄れて樹皮の茶に戻り、光は消える。炭の割れ目は、長さの向きに伸びた亀甲の形（周りより長さの向きに粗い）
    std::vector<std::uint8_t> charBase(emberBytes);
    std::vector<std::uint8_t> charGlow(emberBytes);
    ForEachRow(kEmberSize, [&](std::uint32_t row) {
        const float v = (static_cast<float>(row) + 0.5f) / static_cast<float>(kEmberSize);
        const float burn = 1.0f - Smoothstep(0.35f, 0.95f, v);          // 焦げの強さ（上の端で 1）
        const float heat = Saturate(1.0f - v / 0.55f);                   // 割れ目の光（上の端で 1、v = 0.55 で 0）
        for (std::uint32_t column = 0; column < kEmberSize; ++column) {
            const float u = (static_cast<float>(column) + 0.5f) / static_cast<float>(kEmberSize);
            const CellResult cells = CellNoise(u, v, 12, 6, 911);
            const float crack = 1.0f - Smoothstep(0.0f, 0.09f, cells.m_second - cells.m_first);
            const float grain = Fbm(u, v, 6, 24, 3, 921);
            const float coal = 0.035f + 0.05f * cells.m_random + 0.03f * grain - 0.025f * crack;
            const float barkR = 0.20f + 0.06f * grain;
            const float barkG = 0.13f + 0.04f * grain;
            const float barkB = 0.08f + 0.03f * grain;
            const std::size_t index = (static_cast<std::size_t>(row) * kEmberSize + column) * 4;
            charBase[index] = ToByte(coal * 1.05f * burn + barkR * (1.0f - burn));
            charBase[index + 1] = ToByte(coal * burn + barkG * (1.0f - burn));
            charBase[index + 2] = ToByte(coal * 0.95f * burn + barkB * (1.0f - burn));
            charBase[index + 3] = 255;
            // 割れ目が光り、塊の面も熱い端ではまだらに少し光る
            const float glow = Saturate(heat * heat * (crack * (0.55f + 0.45f * cells.m_random) + 0.18f * Smoothstep(0.55f, 0.8f, grain)));
            charGlow[index] = ToByte(glow);
            charGlow[index + 1] = ToByte(glow);
            charGlow[index + 2] = ToByte(glow);
            charGlow[index + 3] = 255;
        }
    });
    textures.m_charBaseColor = std::make_shared<Engine::Texture>();
    textures.m_charEmissive = std::make_shared<Engine::Texture>();
    if (!textures.m_charBaseColor->Create(device, kEmberSize, kEmberSize, charBase, true, L"CampCharBaseColor", Engine::TextureColorSpace::Color) ||
        !textures.m_charEmissive->Create(device, kEmberSize, kEmberSize, charGlow, true, L"CampCharEmissive", Engine::TextureColorSpace::Color)) {
        return std::nullopt;
    }
    return textures;
}
