#include "Engine/Render/PathTraceLightSampling.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief 輝度の重み（Rec. 709。シェーダーの経路のロシアンルーレットと同じ値）。
        constexpr float kLuminanceR = 0.2126f;
        constexpr float kLuminanceG = 0.7152f;
        constexpr float kLuminanceB = 0.0722f;
        /// @brief 点光源の cos(外側の半角) の印（PunctualLightRecord。−1 より小さければ点光源）。
        constexpr float kPointLightCosOuter = -1.0f;
    } // namespace

    float ComputePathTraceLightWeight(const PunctualLightRecord& record) {
        const Vector4& color = record.m_colorAndSpotCosOuter;
        const float luminance = color.x * kLuminanceR + color.y * kLuminanceG + color.z * kLuminanceB;
        if (!(luminance > 0.0f) || !std::isfinite(luminance)) {
            return 0.0f;
        }
        const float cosOuter = color.w;
        const float solidAngle = cosOuter < kPointLightCosOuter ? 4.0f * Math::kPi : 2.0f * Math::kPi * std::max(1.0f - cosOuter, 0.0f);
        return luminance * solidAngle;
    }

    std::vector<PathTraceLightAlias> BuildPathTraceLightAliasTable(std::span<const float> weights) {
        const std::size_t count = weights.size();
        std::vector<PathTraceLightAlias> table(count);
        if (count == 0) {
            return table;
        }
        double sum = 0.0;
        for (const float weight : weights) {
            sum += std::isfinite(weight) && weight > 0.0f ? static_cast<double>(weight) : 0.0;
        }
        const bool isUniform = !(sum > 0.0) || !std::isfinite(sum);
        // 重みを、平均が 1 になるように直す（scaled[i] = 重み × 数 / 和。small は Windows の見出しのマクロなので smallRows にする）。1 より小さい行と大きい行に分け、小さい行の空きを大きい行で埋める
        std::vector<double> scaled(count);
        std::vector<std::uint32_t> smallRows;
        std::vector<std::uint32_t> largeRows;
        smallRows.reserve(count);
        largeRows.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            const float weight = weights[index];
            const double value = isUniform ? 1.0 : (std::isfinite(weight) && weight > 0.0f ? static_cast<double>(weight) : 0.0) * static_cast<double>(count) / sum;
            scaled[index] = value;
            table[index].m_probability = static_cast<float>(value / static_cast<double>(count));
            (value < 1.0 ? smallRows : largeRows).push_back(static_cast<std::uint32_t>(index));
        }
        while (!smallRows.empty() && !largeRows.empty()) {
            const std::uint32_t less = smallRows.back();
            smallRows.pop_back();
            const std::uint32_t more = largeRows.back();
            table[less].m_threshold = static_cast<float>(scaled[less]);
            table[less].m_alias = more;
            scaled[more] -= 1.0 - scaled[less];
            if (scaled[more] < 1.0) {
                largeRows.pop_back();
                smallRows.push_back(more);
            }
        }
        // 残った行は、誤差の分を除けば 1 ちょうど（自分のまま）
        for (const std::uint32_t index : largeRows) {
            table[index].m_threshold = 1.0f;
            table[index].m_alias = index;
        }
        for (const std::uint32_t index : smallRows) {
            table[index].m_threshold = 1.0f;
            table[index].m_alias = index;
        }
        return table;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
