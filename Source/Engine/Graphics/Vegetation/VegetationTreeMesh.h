#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Engine/Graphics/VertexTypes.h"

namespace Engine {
    class GraphicsDevice;
    class Mesh;
    struct TreeMeshLod;

    /// @brief 手続きの木の形の 1 つの添字の範囲を、草木の型の Mesh にする材料（CPU の値。9e2n の b③ の風）。
    struct VegetationTreeMeshData final {
        std::vector<VertexPositionNormalTexture> m_vertices; ///< 使う頂点だけ（年齢 1 の形。位置は中心 + 中心から頂点。板の UV は上下を Engine の形に直す）
        std::vector<VertexVegetationWind> m_wind;            ///< 同じ数と順の風の重み（TreeVertex の枝・位相・葉・幹の重みと葉ごとの乱数、木の高さ）
        std::vector<std::uint32_t> m_indices;                ///< 使う頂点の番号に振り直した添字
    };

    /// @brief 手続きの木の形（TreeMeshLod）の添字の範囲 [firstIndex, firstIndex + indexCount) から、草木の型の Mesh の材料を作る（D3D12 に触れない）。
    /// @param lod        木の 1 つの LOD の形（借用）
    /// @param firstIndex 範囲の最初の添字（樹皮は 0、板は TreeMeshLod::m_barkIndexCount）
    /// @param indexCount 添字の数（樹皮は m_barkAliveIndexCount、板は m_cardAliveIndexCount。範囲の外の分は使わない）
    /// @param treeHeight 木の高さ（m。TreeStats::m_height。揺れの大きさに掛ける。0 以下か有限でなければ 1）
    /// @return 材料（範囲が空なら、どれも空）
    [[nodiscard]] VegetationTreeMeshData BuildVegetationTreeMeshData(const TreeMeshLod& lod, std::uint32_t firstIndex, std::uint32_t indexCount, float treeHeight);

    /// @brief BuildVegetationTreeMeshData の材料で Mesh を作り、風の重みの流れ（Mesh::CreateVegetationWind）を足す。VegetationComponent の型に入れると、
    ///        標準の VegetationTree で、試作の 3 段の風（幹のしなり・枝の揺れ・葉のはためき）と流れるノイズの風で揺れて描かれる。
    /// @return 作った Mesh（範囲が空か、作れなければ nullptr。Error は Mesh が出す）
    /// @note  読み込み時に使う（ResourceUploader が写し終わるまで待つ）。ゲームが自分で持っていた「添字の範囲の Mesh」（風の重みを落とす形）の代わり。
    [[nodiscard]] std::shared_ptr<Mesh> CreateVegetationTreeMesh(GraphicsDevice& device, const TreeMeshLod& lod, std::uint32_t firstIndex, std::uint32_t indexCount, float treeHeight);
} // namespace Engine
