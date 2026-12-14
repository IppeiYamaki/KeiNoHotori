#include "Engine/Render/PathTraceEnergyTable.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cmath>

#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        // シェーダー（PbrSurfaceMath.hlsli）と同じ値
        constexpr float kMinRoughness = 0.05f;              ///< PBR_MIN_ROUGHNESS
        constexpr float kMinNormalDotView = 1e-4f;          ///< PBR_MIN_NORMAL_DOT_VIEW
        constexpr float kMinVisibilityDenominator = 1e-5f;  ///< PBR_MIN_VISIBILITY_DENOMINATOR

        /// @brief Smith の見え方の項（高さの相関のある形。1 / (4 N·L N·V) を含む。ComputeSmithVisibilityPS と同じ式）。
        [[nodiscard]] float ComputeSmithVisibility(float normalDotLight, float normalDotView, float alpha) {
            const float alphaSq = alpha * alpha;
            const float lightTerm = normalDotView * std::sqrt(normalDotLight * normalDotLight * (1.0f - alphaSq) + alphaSq);
            const float viewTerm = normalDotLight * std::sqrt(normalDotView * normalDotView * (1.0f - alphaSq) + alphaSq);
            return 0.5f / std::max(lightTerm + viewTerm, kMinVisibilityDenominator);
        }

        /// @brief 0 以上 1 未満の、ビットを逆にした値（Hammersley の 2 つ目の次元）。
        [[nodiscard]] float RadicalInverse(std::uint32_t bits) {
            bits = (bits << 16u) | (bits >> 16u);
            bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
            bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
            bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
            bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
            return static_cast<float>(bits) * 2.3283064365386963e-10f;
        }

        /// @brief N·V = normalDotView、粗さ roughness（収める前）の鏡面の方向アルベドの (A, B)。
        void IntegrateDirectionalAlbedo(float normalDotView, float roughness, std::uint32_t sampleCount, float& outA, float& outB) {
            const float alpha = std::clamp(roughness, kMinRoughness, 1.0f) * std::clamp(roughness, kMinRoughness, 1.0f);
            const float alphaSq = alpha * alpha;
            const float viewX = std::sqrt(std::max(1.0f - normalDotView * normalDotView, 0.0f));
            const float viewZ = normalDotView;
            double sumA = 0.0;
            double sumB = 0.0;
            for (std::uint32_t index = 0; index < sampleCount; ++index) {
                const float u1 = (static_cast<float>(index) + 0.5f) / static_cast<float>(sampleCount);
                const float u2 = RadicalInverse(index);
                // GGX の分布に沿った半ベクトル（法線 = +Z）
                const float phi = 2.0f * Math::kPi * u1;
                const float cosTheta = std::sqrt((1.0f - u2) / (1.0f + (alphaSq - 1.0f) * u2));
                const float sinTheta = std::sqrt(std::max(1.0f - cosTheta * cosTheta, 0.0f));
                const float halfX = sinTheta * std::cos(phi); // V は xz の面にあるので、y の成分は V·H にも L.z にも効かない
                const float halfZ = cosTheta;
                const float viewDotHalf = viewX * halfX + viewZ * halfZ;
                // L = 2 (V·H) H − V
                const float lightZ = 2.0f * viewDotHalf * halfZ - viewZ;
                if (lightZ <= 0.0f || viewDotHalf <= 0.0f) {
                    continue;
                }
                // BRDF × cos ÷ pdf（pdf = D N·H / (4 V·H)）= Vis × F × N·L × 4 V·H / N·H
                const float weight = ComputeSmithVisibility(lightZ, std::max(normalDotView, kMinNormalDotView), alpha) * lightZ * 4.0f * viewDotHalf / halfZ;
                const float oneMinus = 1.0f - viewDotHalf;
                const float fresnel = oneMinus * oneMinus * oneMinus * oneMinus * oneMinus;
                sumA += static_cast<double>((1.0f - fresnel) * weight);
                sumB += static_cast<double>(fresnel * weight);
            }
            outA = static_cast<float>(sumA / sampleCount);
            outB = static_cast<float>(sumB / sampleCount);
        }
    } // namespace

    PathTraceEnergyTable BuildPathTraceEnergyTable(std::uint32_t sampleCount) {
        sampleCount = std::max(sampleCount, 1u);
        PathTraceEnergyTable table;
        constexpr std::uint32_t size = PathTraceEnergyTable::kSize;
        for (std::uint32_t row = 0; row < size; ++row) {
            // 下限 0.05 と 1 の両端を含む等間隔（粗さ 1 の値を持つ。下限より下はシェーダーが引かないので、格子を置かない）
            const float roughness = kMinRoughness + (1.0f - kMinRoughness) * static_cast<float>(row) / static_cast<float>(size - 1);
            double averageA = 0.0;
            double averageB = 0.0;
            for (std::uint32_t column = 0; column < size; ++column) {
                const float normalDotView = (static_cast<float>(column) + 0.5f) / static_cast<float>(size);
                float a = 0.0f;
                float b = 0.0f;
                IntegrateDirectionalAlbedo(normalDotView, roughness, sampleCount, a, b);
                const std::size_t offset = (static_cast<std::size_t>(row) * size + column) * 2;
                table.m_directional[offset] = a;
                table.m_directional[offset + 1] = b;
                // E_avg = 2∫E(μ) μ dμ（真ん中の点の和）
                averageA += 2.0 * a * normalDotView / size;
                averageB += 2.0 * b * normalDotView / size;
            }
            table.m_average[static_cast<std::size_t>(row) * 2] = static_cast<float>(averageA);
            table.m_average[static_cast<std::size_t>(row) * 2 + 1] = static_cast<float>(averageB);
        }
        return table;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
