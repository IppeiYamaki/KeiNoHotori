#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Ray.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief レイと地形の当たり（TerrainHeightField::TryRaycast が返す。値は地形のローカルの空間）。
    struct TerrainRayHit final {
        Vector3 m_point;         ///< 当たった点
        Vector3 m_normal;        ///< 当たった三角形の上向きの法線（長さ 1。下から当たっても上向き）
        float m_distance = 0.0f; ///< 始点から当たった点までの距離（0 以上）
    };

    /// @brief 地形の高さの格子（CPU の値。9 の段の 9e2n。D3D12 に触れないので、どのスレッドで作って読んでもよい）。
    /// @note  ローカルの空間で、点 (ix, iz) の位置は (ix × 枡の大きさ, 高さ, iz × 枡の大きさ)。点は z の行ごとに x の順に並ぶ（番号 = iz × x の点の数 + ix）。
    ///        枡 (ix, iz) は、角 00 = (ix, iz)、10 = (ix + 1, iz)、01 = (ix, iz + 1)、11 = (ix + 1, iz + 1) の 2 つの三角形 (00, 01, 11) と (00, 11, 10) に分ける
    ///        （対角線は 00 から 11。上から見て時計回りが表。MeshPrimitives の平面と同じ向き）。TerrainChunkMesh の形と、高さと法線とレイの問い合わせは、
    ///        どれもこの分け方を使う（問い合わせは一番細かい形で答える。足が浮かない）。
    ///        地形を大きく作り変える手は無い（9 の段の roadmap09）ので、作った後の高さの書き換えの口は持たない（作り直すなら TryCreate から）。
    class TerrainHeightField final {
    public:
        /// @brief 1 つの軸の点の数の最小（枡が 1 つ）。
        static constexpr std::uint32_t kMinSampleCount = 2;
        /// @brief 1 つの軸の点の数の最大（4096 枡。点は合わせて約 1,678 万、高さだけで 64 MB。ゲームの谷は 513）。
        static constexpr std::uint32_t kMaxSampleCount = 4097;
        /// @brief 高さの絶対値の最大（メートル。float の桁が落ちて、問い合わせと形がずれないように）。
        static constexpr float kMaxAbsoluteHeight = 100000.0f;
        /// @brief 枡の大きさの最大（メートル）。
        static constexpr float kMaxCellSize = 10000.0f;

        /// @brief 高さの格子を作る。
        /// @param heights      高さ（メートル。sampleCountX × sampleCountZ 個。z の行ごとに x の順）
        /// @param sampleCountX x の向きの点の数（kMinSampleCount〜kMaxSampleCount）
        /// @param sampleCountZ z の向きの点の数（kMinSampleCount〜kMaxSampleCount）
        /// @param cellSize     枡の大きさ（メートル。0 より大きく kMaxCellSize 以下）
        /// @return 誤り（点の数が範囲の外、高さの数が合わない、枡の大きさが範囲の外か有限でない、有限でないか絶対値が kMaxAbsoluteHeight を超える高さ）なら、
        ///         最初の 1 つの Error を出して std::nullopt
        [[nodiscard]] static std::optional<TerrainHeightField> TryCreate(std::vector<float> heights, std::uint32_t sampleCountX, std::uint32_t sampleCountZ, float cellSize);

        [[nodiscard]] std::uint32_t GetSampleCountX() const { return m_sampleCountX; }
        [[nodiscard]] std::uint32_t GetSampleCountZ() const { return m_sampleCountZ; }
        /// @brief x の向きの枡の数（点の数 − 1）。
        [[nodiscard]] std::uint32_t GetCellCountX() const { return m_sampleCountX - 1; }
        /// @brief z の向きの枡の数（点の数 − 1）。
        [[nodiscard]] std::uint32_t GetCellCountZ() const { return m_sampleCountZ - 1; }
        [[nodiscard]] float GetCellSize() const { return m_cellSize; }
        /// @brief x の向きの大きさ（枡の数 × 枡の大きさ。メートル）。
        [[nodiscard]] float GetSizeX() const { return static_cast<float>(GetCellCountX()) * m_cellSize; }
        /// @brief z の向きの大きさ（枡の数 × 枡の大きさ。メートル）。
        [[nodiscard]] float GetSizeZ() const { return static_cast<float>(GetCellCountZ()) * m_cellSize; }
        [[nodiscard]] float GetMinHeight() const { return m_minHeight; }
        [[nodiscard]] float GetMaxHeight() const { return m_maxHeight; }
        /// @brief 全部の高さ（z の行ごとに x の順）。
        [[nodiscard]] std::span<const float> GetSamples() const { return m_heights; }
        /// @brief 点 (x, z) の高さ（番号が範囲の外ならアサートで止め、Release では端に収めて読む）。
        [[nodiscard]] float GetSample(std::uint32_t x, std::uint32_t z) const;

        /// @brief ローカルの (x, z) の地面の高さ（一番細かい形の三角形の上の値）。
        /// @return (x, z) が地形の外（0 未満か大きさを超える）か有限でなければ std::nullopt（縁の上はちょうど含む）
        [[nodiscard]] std::optional<float> TryGetHeight(float x, float z) const;

        /// @brief ローカルの (x, z) の地面の法線（一番細かい形の、その点を含む三角形の上向きの法線。長さ 1）。
        /// @return (x, z) が地形の外か有限でなければ std::nullopt。三角形の境の上は、TryGetHeight と同じ三角形を選ぶ
        [[nodiscard]] std::optional<Vector3> TryGetNormal(float x, float z) const;

        /// @brief レイ（地形のローカルの空間）と地形の一番近い当たり。三角形の表からも裏からも当たる。
        /// @param ray         レイ（IsValid でなければ当たらない）
        /// @param maxDistance 届く距離（0 より大きい値。+inf はどこまでも。0 以下か NaN なら当たらない）
        /// @return 当たらなければ std::nullopt（地形の外を通る、届かない、三角形の面に沿って進む）
        [[nodiscard]] std::optional<TerrainRayHit> TryRaycast(const Ray& ray, float maxDistance) const;

    private:
        TerrainHeightField() = default;

        /// @brief (x, z) を含む枡（outCellX、outCellZ）と、枡の中の位置（outU、outV。0〜1）。(x, z) が外か有限でなければ false（出力は変えない）。
        [[nodiscard]] bool TryLocateCell(float x, float z, std::uint32_t& outCellX, std::uint32_t& outCellZ, float& outU, float& outV) const;

        std::vector<float> m_heights;
        std::uint32_t m_sampleCountX = 0;
        std::uint32_t m_sampleCountZ = 0;
        float m_cellSize = 0.0f;
        float m_minHeight = 0.0f;
        float m_maxHeight = 0.0f;
    };
} // namespace Engine
