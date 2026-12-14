#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Engine/Graphics/Terrain/TerrainChunkMesh.h"
#include "Engine/Graphics/Terrain/TerrainHeightField.h"

namespace Engine {
    class GraphicsDevice;
    class Mesh;

    /// @brief 地形の塊ごと・LOD の段ごとの Mesh（GPU の資源。TerrainComponent が描く。9 の段の 9e2n の a②）。
    /// @note  塊の並びは z の行ごとに x の順（番号 = 塊 z × x の塊の数 + 塊 x）。作った高さの格子と組にして使う（TerrainComponent::SetTerrain が数を確かめる）。
    struct TerrainMeshSet final {
        std::uint32_t m_chunkCellCount = kTerrainChunkCellCount; ///< 塊の 1 辺の枡の数（TryCreateTerrainMeshSet に渡した数）
        std::uint32_t m_chunkCountX = 0;
        std::uint32_t m_chunkCountZ = 0;
        std::vector<TerrainChunkBounds> m_bounds;                                       ///< 塊の範囲と箱（地形のローカルの空間）
        std::vector<std::array<std::shared_ptr<Mesh>, kTerrainLodCount>> m_meshes;       ///< 塊ごとの段 0〜3 の Mesh

        [[nodiscard]] std::uint32_t GetChunkCount() const { return m_chunkCountX * m_chunkCountZ; }
    };

    /// @brief 1 回のアップロード（ResourceUploader の Begin から End）にまとめる Mesh の数（TryCreateTerrainMeshSet が、自分で開いたときだけ区切る）。
    inline constexpr std::uint32_t kTerrainMeshUploadBatchSize = 64;

    /// @brief 高さの格子から、全部の塊と段の Mesh を作る（主のスレッド。読み込みのとき。アップロードは、kTerrainMeshUploadBatchSize 個の Mesh ごとに
    ///        区切って GPU を待つ（一時のバッファを、全部の Mesh の分まで同時に持たないため）。呼ぶ側が先に開いていれば、区切らずにそれに乗る）。
    /// @param chunkCellCount 塊の 1 辺の枡の数（既定 kTerrainChunkCellCount。IsValidTerrainChunkCellCount でなければ、Error を出して std::nullopt）
    /// @return 塊の形か Mesh を作れなければ（Error は作る所が出す）std::nullopt
    /// @note  Mesh は、塊と段ごとに 1 つ。Mesh 1 つは、GPU のバッファを 3〜4 本（頂点、インデックス、輪郭線の法線。メッシュシェーダーのある GPU は
    ///        メッシュレットも）持ち、バッファ 1 本は 64 KiB 刻みで、メッシュシェーダーのある GPU ではシェーダーから見える枡も 3 つ借りる（容量は 4,096）。
    ///        レイの影か遮蔽（AO）を使うフレームは、描く要求に積んだ Mesh ごとに、加速構造 1 つと枡 2 つが増える（Mesh を手放すまで返らない）。
    ///        数（1 m の枡、513 × 513 点。中身は約 22〜24 MB）:
    ///        - 32 枡の塊（既定）: 1,024 の Mesh。バッファは約 192〜256 MiB、枡は 3,072（レイの影か AO で最大 +2,048）。**大きな地形には向かない**。
    ///        - 64 枡の塊: 256 の Mesh。バッファは約 64〜84 MiB、枡は 768（レイの影か AO で最大 +512）。
    ///        大きな地形は、塊を大きくして作る（塊が大きいと、LOD の段が大きな四角ごとに替わる）。
    ///        Scene からは GraphicsDevice に届かないので、ゲーム（GameMain や、DemoScene の TryCreateMeshes の形）が呼んで、TerrainComponent に渡す。
    ///        形を作る CPU の段を働き手で回すのは後（8e の裏読みの形に乗せるとき）。
    [[nodiscard]] std::optional<TerrainMeshSet> TryCreateTerrainMeshSet(GraphicsDevice& device, const TerrainHeightField& field,
        std::uint32_t chunkCellCount = kTerrainChunkCellCount);
} // namespace Engine
