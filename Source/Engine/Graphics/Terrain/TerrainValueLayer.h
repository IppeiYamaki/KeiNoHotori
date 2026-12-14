#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Engine {
    /// @brief 地形の点ごとの 8 ビットの値の層（歩ける範囲など。9 の段の 9e2n。D3D12 に触れない CPU の値で、GPU には送らない）。
    /// @note  点の並びと位置は TerrainHeightField と同じ（点 (ix, iz) はローカルの (ix × 枡の大きさ, iz × 枡の大きさ)。番号 = iz × x の点の数 + ix）。
    ///        問い合わせは、周りの 4 点の値を補って 0〜1 で返す（値 0 が 0、値 255 が 1。0.5 のようなしきい値で切った境が、枡の形の階段にならない）。
    ///        作った後に値を書き換える口は無い（作り直して、置き直す）。
    class TerrainValueLayer final {
    public:
        /// @brief 層を作る。
        /// @param values       値（sampleCountX × sampleCountZ 個。z の行ごとに x の順）
        /// @param sampleCountX x の向きの点の数（TerrainHeightField と同じ範囲）
        /// @param sampleCountZ z の向きの点の数（TerrainHeightField と同じ範囲）
        /// @param cellSize     枡の大きさ（メートル。TerrainHeightField と同じ範囲）
        /// @return 誤り（点の数が範囲の外、値の数が合わない、枡の大きさが範囲の外か有限でない）なら、最初の 1 つの Error を出して std::nullopt
        [[nodiscard]] static std::optional<TerrainValueLayer> TryCreate(std::vector<std::uint8_t> values, std::uint32_t sampleCountX, std::uint32_t sampleCountZ, float cellSize);

        [[nodiscard]] std::uint32_t GetSampleCountX() const { return m_sampleCountX; }
        [[nodiscard]] std::uint32_t GetSampleCountZ() const { return m_sampleCountZ; }
        [[nodiscard]] float GetCellSize() const { return m_cellSize; }
        /// @brief 全部の値（z の行ごとに x の順）。
        [[nodiscard]] std::span<const std::uint8_t> GetSamples() const { return m_values; }
        /// @brief 点 (x, z) の値（番号が範囲の外ならアサートで止め、Release では端に収めて読む）。
        [[nodiscard]] std::uint8_t GetSample(std::uint32_t x, std::uint32_t z) const;

        /// @brief ローカルの (x, z) の値（周りの 4 点の値を双線形に補い、255 で割った 0〜1）。
        /// @return (x, z) が層の外（0 未満か大きさを超える）か有限でなければ std::nullopt（縁の上はちょうど含む。TerrainHeightField::TryGetHeight と同じ範囲）
        [[nodiscard]] std::optional<float> TryGetValue(float x, float z) const;

    private:
        TerrainValueLayer() = default;

        std::vector<std::uint8_t> m_values;
        std::uint32_t m_sampleCountX = 0;
        std::uint32_t m_sampleCountZ = 0;
        float m_cellSize = 0.0f;
    };
} // namespace Engine
