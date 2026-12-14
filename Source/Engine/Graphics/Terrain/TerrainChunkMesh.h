#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "Engine/Graphics/MeshData.h"
#include "Engine/Graphics/Terrain/TerrainHeightField.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 地形の塊の 1 辺の枡の数の既定（32。1 m の枡なら 32 m の塊。9e2n の問 2 の A）。塊と段ごとに Mesh を 1 つ作るので、大きな地形では、
    ///        塊を大きくして Mesh の数を減らす（512 枡四方の地形は、32 枡の塊なら 256 塊 × 4 段 = 1,024 の Mesh、64 枡の塊なら 64 塊 × 4 段 = 256 の Mesh。
    ///        数は TerrainMeshSet.h）。
    inline constexpr std::uint32_t kTerrainChunkCellCount = 32;
    /// @brief 塊の 1 辺の枡の数として選べる範囲（この間の、kTerrainMinChunkCellCount の倍数。小さい方は、いちばん粗い段の点の間隔 = 8 枡）。
    inline constexpr std::uint32_t kTerrainMinChunkCellCount = 8;
    inline constexpr std::uint32_t kTerrainMaxChunkCellCount = 256;
    /// @brief 地形の LOD の段の数（段 k の点の間隔は 2^k 枡。0: 1 枡、1: 2 枡、2: 4 枡、3: 8 枡）。
    inline constexpr std::uint32_t kTerrainLodCount = 4;

    /// @brief 地形の塊の範囲と、境界の箱（地形のローカルの空間）。
    struct TerrainChunkBounds final {
        std::uint32_t m_firstCellX = 0; ///< 塊の最初の枡（x）
        std::uint32_t m_firstCellZ = 0; ///< 塊の最初の枡（z）
        std::uint32_t m_cellCountX = 0; ///< 塊の枡の数（x。端の塊は kTerrainChunkCellCount より少ないことがある）
        std::uint32_t m_cellCountZ = 0; ///< 塊の枡の数（z）
        Vector3 m_min;                  ///< 箱の最小（高さは塊の点の最小）
        Vector3 m_max;                  ///< 箱の最大（高さは塊の点の最大）
    };

    /// @brief 塊の 1 辺の枡の数として選べる値か（kTerrainMinChunkCellCount〜kTerrainMaxChunkCellCount の、kTerrainMinChunkCellCount の倍数）。
    [[nodiscard]] constexpr bool IsValidTerrainChunkCellCount(std::uint32_t chunkCellCount) {
        return chunkCellCount >= kTerrainMinChunkCellCount && chunkCellCount <= kTerrainMaxChunkCellCount && chunkCellCount % kTerrainMinChunkCellCount == 0;
    }

    /// @brief x の向きの塊の数（枡の数を chunkCellCount で割って切り上げた数）。
    /// @param chunkCellCount 塊の 1 辺の枡の数（IsValidTerrainChunkCellCount でなければ、アサートで止め、既定の数で数える。下の関数も同じ）
    [[nodiscard]] std::uint32_t GetTerrainChunkCountX(const TerrainHeightField& field, std::uint32_t chunkCellCount = kTerrainChunkCellCount);
    /// @brief z の向きの塊の数（枡の数を chunkCellCount で割って切り上げた数）。
    [[nodiscard]] std::uint32_t GetTerrainChunkCountZ(const TerrainHeightField& field, std::uint32_t chunkCellCount = kTerrainChunkCellCount);

    /// @brief 塊 (chunkX, chunkZ) の範囲と境界の箱（スカートは入れない）。
    /// @return 塊の番号が範囲の外なら std::nullopt
    [[nodiscard]] std::optional<TerrainChunkBounds> TryGetTerrainChunkBounds(const TerrainHeightField& field, std::uint32_t chunkX, std::uint32_t chunkZ,
        std::uint32_t chunkCellCount = kTerrainChunkCellCount);

    /// @brief 塊 (chunkX, chunkZ) の LOD の段 lod の形（Mesh の材料。CPU の値。D3D12 に触れないので、8e の働き手で作ってよい）。
    /// @return 塊の番号か段が範囲の外なら Error を出して std::nullopt
    /// @note  点は、塊の最初の枡から 2^lod 枡ごとに置き、塊の終わりの縁の点は、間隔に合わなくても必ず置く（端の塊も、隣の塊と縁の点がそろう）。
    ///        三角形の分け方は TerrainHeightField と同じ（対角線は 00 から 11、上から見て時計回りが表）。頂点の位置は地形のローカルの空間（点 (ix, iz) は
    ///        (ix × 枡の大きさ, 高さ, iz × 枡の大きさ)）。法線は、その段の間隔での高さの中心差分（地形の縁では片側の差分）。UV は地形全体で 0〜1
    ///        （u = x ÷ x の大きさ、v = z ÷ z の大きさ。重みと重ねの絵の行 0 は z = 0 の側）。
    ///        4 辺に、縁の頂点から下へ垂らす帯（スカート）を付け、外向きを表にする。隣の塊と LOD の段が違って縁の高さがずれても、高い側の帯が隙間を
    ///        ふさぐ。帯の深さは辺ごとに「この段の縁と、ほかの段の縁の高さの差の最大 + 枡の大きさ」（どの段の隣とも隙間が出ない）。帯の頂点の法線と
    ///        UV は縁の頂点と同じ（隙間から見える帯が、地面と同じ色に見える）。サブメッシュは 1 つ（名前 "Terrain"。地面の三角形の後に帯の三角形）。
    [[nodiscard]] std::optional<MeshSourceData> TryBuildTerrainChunkMesh(const TerrainHeightField& field, std::uint32_t chunkX, std::uint32_t chunkZ, std::uint32_t lod,
        std::uint32_t chunkCellCount = kTerrainChunkCellCount);

    /// @brief 塊の箱から point までの距離（箱の中なら 0。LOD の段を選ぶときに使う）。
    [[nodiscard]] float ComputeTerrainChunkDistance(const TerrainChunkBounds& bounds, const Vector3& point);

    /// @brief 距離から LOD の段を選ぶ（段 k は、距離が thresholds[k − 1] 以上の段のうち一番大きい k。thresholds は小さい順）。
    /// @param distance   塊までの距離（NaN なら 0 の段）
    /// @param thresholds 段を下げる距離（段 1、段 2、段 3 の順。小さい順でなければアサートで止め、Release では小さい順でない所から先を数えない）
    [[nodiscard]] std::uint32_t SelectTerrainChunkLod(float distance, const std::array<float, kTerrainLodCount - 1>& thresholds);
} // namespace Engine
