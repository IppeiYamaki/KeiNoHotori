#pragma once

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <cstdint>

namespace Engine {
    /// @brief パストレースの鏡面の方向アルベドの表（エネルギーの表。計画の問 5 の A と問 T25。PT3）。
    /// @note  鏡面（GGX の分布 + 高さの相関のある Smith + Schlick のフレネル。ラスターと同じ式。PbrSurfaceMath.hlsli）の方向アルベド E(N·V, 粗さ, F0) を、
    ///        F0 の 1 次式 E = F0 × A + B の 2 つの値（A, B）で持つ（F90 は 1）。N·V と粗さの 32 × 32 の格子（N·V は画素の真ん中の値。粗さは下限 0.05 と 1 の
    ///        両端を含む等間隔（粗さ 1 の近くで E が急に変わるので、端の値を持つ。シェーダーは下限より下を引かない））と、粗さごとの平均 E_avg = 2∫E(μ) μ dμ（同じ A, B の形）の 32 の列。
    ///        パストレースだけが使う: 金属の側は多重散乱の分（金属 × 基本色 (1 − E)/E × E(基本色) / E(混ぜた F0)）を鏡面に足し、金属でない側の拡散は ρ(1 − E(V))(1 − E(L)) / (π(1 − E_avg)) にする
    ///        （白い炉の試験で、全部の光が返る）。PathTracePass が起動のときに 1 回作り、パストレースのフレームだけアップロードのリングに書く
    ///        （並びは PathTraceLighting.hlsli の PATH_TRACE_ENERGY_* と同じ。float2 の m_directional の後に m_average）。
    struct PathTraceEnergyTable {
        static constexpr std::uint32_t kSize = 32;                                        ///< 格子の 1 辺（N·V と粗さ）
        std::array<float, static_cast<std::size_t>(kSize) * kSize * 2> m_directional{}; ///< [粗さ][N·V] の (A, B)。粗さ j は 0.05 + 0.95 j / (kSize − 1)、N·V i は (i + 0.5) / kSize
        std::array<float, static_cast<std::size_t>(kSize) * 2> m_average{};             ///< [粗さ] の平均の (A, B)

        /// @brief リングに書くバイトの数（m_directional の後に m_average）。
        static constexpr std::size_t kByteSize = sizeof(float) * (static_cast<std::size_t>(kSize) * kSize * 2 + static_cast<std::size_t>(kSize) * 2);
    };

    /// @brief エネルギーの表を数値積分で作る（決まった点の並び（Hammersley）で GGX の半ベクトルを引く。乱数を使わないので、いつも同じ値）。
    /// @param sampleCount 1 つの格子の点の数（1 以上。既定 512）
    /// @return 作った表
    [[nodiscard]] PathTraceEnergyTable BuildPathTraceEnergyTable(std::uint32_t sampleCount = 512);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
