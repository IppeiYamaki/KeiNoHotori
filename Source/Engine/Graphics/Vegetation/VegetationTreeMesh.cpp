#include "Engine/Graphics/Vegetation/VegetationTreeMesh.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/Procedural/TreeGenerator.h"

namespace Engine {
    VegetationTreeMeshData BuildVegetationTreeMeshData(const TreeMeshLod& lod, std::uint32_t firstIndex, std::uint32_t indexCount, float treeHeight) {
        VegetationTreeMeshData data;
        const std::size_t first = std::min<std::size_t>(firstIndex, lod.m_indices.size());
        const std::size_t last = std::min<std::size_t>(first + indexCount, lod.m_indices.size());
        if (first >= last) {
            return data;
        }
        const float height = std::isfinite(treeHeight) && treeHeight > 0.0f ? treeHeight : 1.0f;
        constexpr std::uint32_t kUnused = std::numeric_limits<std::uint32_t>::max();
        std::vector<std::uint32_t> remap(lod.m_vertices.size(), kUnused);
        data.m_indices.reserve(last - first);
        for (std::size_t i = first; i < last; ++i) {
            const std::uint32_t source = lod.m_indices[i];
            if (source >= lod.m_vertices.size()) {
                continue; // 形の誤り（生成器は作らない）。その添字は使わない
            }
            if (remap[source] == kUnused) {
                remap[source] = static_cast<std::uint32_t>(data.m_vertices.size());
                const TreeVertex& from = lod.m_vertices[source];
                const bool isCard = from.m_kind != 0.0f; // 樹皮でない（葉・花・葉の塊の板）
                VertexPositionNormalTexture vertex;
                vertex.m_position = from.m_center + from.m_offset;
                vertex.m_normal = from.m_normal;
                vertex.m_texCoord = Vector2(from.m_texCoord.x, isCard ? 1.0f - from.m_texCoord.y : from.m_texCoord.y);
                data.m_vertices.push_back(vertex);
                VertexVegetationWind wind;
                wind.m_weights = Vector4(from.m_branchWeight, from.m_phase, from.m_leafWeight, from.m_trunkWeight);
                wind.m_extra = Vector2(from.m_random, height);
                data.m_wind.push_back(wind);
            }
            data.m_indices.push_back(remap[source]);
        }
        // 三角形の途中で切れた範囲は、3 の倍数に切り詰める（呼ぶ側の範囲は 3 の倍数の決まり）
        const std::size_t whole = data.m_indices.size() - data.m_indices.size() % 3;
        data.m_indices.resize(whole);
        return data;
    }

    std::shared_ptr<Mesh> CreateVegetationTreeMesh(GraphicsDevice& device, const TreeMeshLod& lod, std::uint32_t firstIndex, std::uint32_t indexCount, float treeHeight) {
        const VegetationTreeMeshData data = BuildVegetationTreeMeshData(lod, firstIndex, indexCount, treeHeight);
        if (data.m_indices.empty()) {
            return nullptr;
        }
        auto mesh = std::make_shared<Mesh>();
        if (!mesh->Create(device, data.m_vertices, data.m_indices) || !mesh->CreateVegetationWind(device, data.m_wind)) {
            return nullptr;
        }
        return mesh;
    }
} // namespace Engine
