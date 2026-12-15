#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Render/ShaderConstants.h"

namespace Engine {
    /// @brief パストレースの点とスポットの別名の表（alias table）の 1 行（16 バイト。PathTraceLighting.hlsli の LoadPathTraceLightAlias と同じ並び。PT4。計画の問 T31）。
    /// @note  一様な乱数で行 i を選び、もう 1 つの数が m_threshold より小さければ i、そうでなければ m_alias の光を使う。m_probability は、光 i が選ばれる確率
    ///        （重み / 重みの和）。候補から 1 つに絞るとき（RIS）の重みの分母に使う。
    struct PathTraceLightAlias {
        float m_threshold = 1.0f;   ///< 行 i を選んだときに、i のままにする確率（0〜1）
        std::uint32_t m_alias = 0;  ///< i にしなかったときの光の番号
        float m_probability = 0.0f; ///< 光 i が選ばれる確率（重み / 重みの和）
        std::uint32_t m_reserved = 0;
    };
    static_assert(sizeof(PathTraceLightAlias) == 16, "PathTraceLighting.hlsli's LoadPathTraceLightAlias must be updated together.");

    /// @brief 点とスポットの、別名の表の重み（光の力の見積もり: 色の輝度 × 照らす立体角。点は 4π、スポットは外の円錐の 2π(1 − cos)。範囲と影は見ない）。
    /// @param record 光の記録（パストレースの色は × π のままでよい。比だけを使う）
    /// @return 0 以上の重み（照らさない光は 0）
    [[nodiscard]] float ComputePathTraceLightWeight(const PunctualLightRecord& record);

    /// @brief 重みの列から、別名の表を作る（Vose の方法。重みが全部 0 か負か有限でなければ、どの光も同じ重みにする）。
    /// @param weights 光ごとの重み（0 以上）
    /// @return weights と同じ数の行（weights が空なら空）
    [[nodiscard]] std::vector<PathTraceLightAlias> BuildPathTraceLightAliasTable(std::span<const float> weights);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
