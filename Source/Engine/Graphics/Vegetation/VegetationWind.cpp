#include "Engine/Graphics/Vegetation/VegetationWind.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Engine {
    namespace {
        /// @brief 0 以上の有限に収める（NaN と負は 0、無限大は上限）。
        [[nodiscard]] float ClampNonNegative(float value, float upper) {
            if (std::isnan(value) || value <= 0.0f) {
                return 0.0f;
            }
            return std::min(value, upper);
        }

        /// @brief 格子の点の値（0〜1。自作のハッシュ。周期 period で巻き戻した番号から作るので、端は向かいの端と同じ値）。
        [[nodiscard]] float LatticeValue(std::int32_t x, std::int32_t y, std::int32_t period, std::uint32_t seed) {
            const auto wrap = [period](std::int32_t v) { return static_cast<std::uint32_t>(((v % period) + period) % period); };
            std::uint32_t h = wrap(x) * 0x8DA6B343u ^ wrap(y) * 0xD8163841u ^ seed * 0xCB1AB31Fu;
            h ^= h >> 13;
            h *= 0x5BD1E995u;
            h ^= h >> 15;
            return static_cast<float>(h & 0xFFFFu) / 65535.0f;
        }

        /// @brief 周期 period の格子の値のノイズを、(u, v)（格子の単位）で読む（なめらかな補間）。
        [[nodiscard]] float ValueNoise(float u, float v, std::int32_t period, std::uint32_t seed) {
            const float fu = std::floor(u);
            const float fv = std::floor(v);
            const auto x = static_cast<std::int32_t>(fu);
            const auto y = static_cast<std::int32_t>(fv);
            const float tx = u - fu;
            const float ty = v - fv;
            const float sx = tx * tx * (3.0f - 2.0f * tx);
            const float sy = ty * ty * (3.0f - 2.0f * ty);
            const float a = LatticeValue(x, y, period, seed);
            const float b = LatticeValue(x + 1, y, period, seed);
            const float c = LatticeValue(x, y + 1, period, seed);
            const float d = LatticeValue(x + 1, y + 1, period, seed);
            return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
        }
    } // namespace

    VegetationWindSettings SanitizeVegetationWindSettings(const VegetationWindSettings& value, const Vector2& previousDirection) {
        VegetationWindSettings result;
        const float length = std::sqrt(value.m_direction.x * value.m_direction.x + value.m_direction.y * value.m_direction.y);
        result.m_direction = std::isfinite(length) && length > 1e-6f ? Vector2(value.m_direction.x / length, value.m_direction.y / length) : previousDirection;
        result.m_strength = ClampNonNegative(value.m_strength, 100.0f);
        result.m_speed = ClampNonNegative(value.m_speed, 1000.0f);
        return result;
    }

    Vector2 AdvanceVegetationWindFlow(const Vector2& flow, const VegetationWindSettings& wind, float deltaTime) {
        if (!std::isfinite(deltaTime) || deltaTime <= 0.0f) {
            return flow;
        }
        const auto advance = [&](float value, float direction) {
            const float next = value + direction * wind.m_speed * deltaTime;
            const float wrapped = std::fmod(next, kVegetationWindNoisePeriod);
            return std::isfinite(wrapped) ? (wrapped < 0.0f ? wrapped + kVegetationWindNoisePeriod : wrapped) : 0.0f;
        };
        return Vector2(advance(flow.x, wind.m_direction.x), advance(flow.y, wind.m_direction.y));
    }

    float ComputeVegetationWindMargin(float boundingRadius, float strength, float bend, bool isTree) {
        const float radius = std::isfinite(boundingRadius) && boundingRadius > 0.0f ? boundingRadius : 0.0f;
        const float s = ClampNonNegative(strength, 100.0f);
        if (isTree) {
            // 試作の 3 段の最大（流れるノイズで 1.5 倍）: 幹 0.04 × 高さ × 1.3、枝 0.25 × 2.5、葉 0.06（高さは包む球の半径で上から押さえる）
            return s * 1.5f * (0.06f * radius + 0.7f);
        }
        // 曲がり: 倍率 × 強さ × 0.8 × 高さ（波・突風・揺れの最大は 1。高さは包む球の半径で上から押さえる）
        return ClampNonNegative(bend, 100.0f) * s * 0.8f * radius;
    }

    std::vector<std::uint8_t> BuildVegetationWindNoise(std::uint32_t seed) {
        constexpr std::uint32_t size = kVegetationWindNoiseSize;
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * size * 4);
        for (std::uint32_t y = 0; y < size; ++y) {
            for (std::uint32_t x = 0; x < size; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(size);
                const float v = static_cast<float>(y) / static_cast<float>(size);
                // 粗い 4 マスと細かい 8 マス（どちらも絵の 1 辺で周期が閉じる）
                const float value = 0.65f * ValueNoise(u * 4.0f, v * 4.0f, 4, seed) + 0.35f * ValueNoise(u * 8.0f, v * 8.0f, 8, seed + 17u);
                const std::size_t i = (static_cast<std::size_t>(y) * size + x) * 4;
                pixels[i + 0] = static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
                pixels[i + 1] = 0;
                pixels[i + 2] = 0;
                pixels[i + 3] = 255;
            }
        }
        return pixels;
    }
} // namespace Engine
