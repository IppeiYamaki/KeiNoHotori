#include "Engine/Graphics/Terrain/TerrainMeshSet.h"

#include <format>
#include <utility>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshData.h"
#include "Engine/Graphics/ResourceUploader.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    std::optional<TerrainMeshSet> TryCreateTerrainMeshSet(GraphicsDevice& device, const TerrainHeightField& field, std::uint32_t chunkCellCount) {
        if (!IsValidTerrainChunkCellCount(chunkCellCount)) {
            ENGINE_LOG_ERROR(std::format("failed: terrain chunk cell count {} is not valid (a multiple of {} between {} and {}).", chunkCellCount, kTerrainMinChunkCellCount,
                kTerrainMinChunkCellCount, kTerrainMaxChunkCellCount));
            return std::nullopt;
        }
        TerrainMeshSet set;
        set.m_chunkCellCount = chunkCellCount;
        set.m_chunkCountX = GetTerrainChunkCountX(field, chunkCellCount);
        set.m_chunkCountZ = GetTerrainChunkCountZ(field, chunkCellCount);
        set.m_bounds.reserve(set.GetChunkCount());
        set.m_meshes.reserve(set.GetChunkCount());
        // 写しを Begin / End にまとめる（Mesh::Create は、開いている ResourceUploader に積むだけで待たない。End で GPU を待つ）。自分で開いたときは、
        // kTerrainMeshUploadBatchSize 個の Mesh ごとに区切る（一時のバッファは End まで手放されないので、全部の Mesh の分を同時に持たない）
        ResourceUploader& uploader = device.GetResourceUploader();
        const bool hasOpenedUploader = !uploader.IsOpen();
        if (hasOpenedUploader && !uploader.Begin()) {
            return std::nullopt; // Error は ResourceUploader が出す
        }
        bool isCreated = true;
        std::uint32_t batchMeshCount = 0;
        for (std::uint32_t chunkZ = 0; chunkZ < set.m_chunkCountZ && isCreated; ++chunkZ) {
            for (std::uint32_t chunkX = 0; chunkX < set.m_chunkCountX && isCreated; ++chunkX) {
                const std::optional<TerrainChunkBounds> bounds = TryGetTerrainChunkBounds(field, chunkX, chunkZ, chunkCellCount);
                isCreated = bounds.has_value();
                if (!isCreated) {
                    break;
                }
                set.m_bounds.push_back(*bounds);
                std::array<std::shared_ptr<Mesh>, kTerrainLodCount>& meshes = set.m_meshes.emplace_back();
                for (std::uint32_t lod = 0; lod < kTerrainLodCount && isCreated; ++lod) {
                    if (hasOpenedUploader && batchMeshCount >= kTerrainMeshUploadBatchSize) {
                        // ここまでの分を写し終えて、一時のバッファを手放してから、次の区切りを開く（Error は ResourceUploader が出す）
                        isCreated = uploader.End() && uploader.Begin();
                        batchMeshCount = 0;
                        if (!isCreated) {
                            break;
                        }
                    }
                    ++batchMeshCount;
                    std::optional<MeshSourceData> source = TryBuildTerrainChunkMesh(field, chunkX, chunkZ, lod, chunkCellCount);
                    std::optional<PreparedMeshData> prepared = source ? TryPrepareMeshData(std::move(*source), device.IsMeshShaderSupported()) : std::nullopt;
                    auto mesh = std::make_shared<Mesh>();
                    isCreated = prepared.has_value() && mesh->Create(device, std::move(*prepared));
                    meshes[lod] = std::move(mesh);
                }
            }
        }
        // 開いたままなら閉じる（区切りの End か Begin が失敗したときは、もう閉じている）
        if (hasOpenedUploader && uploader.IsOpen() && !uploader.End()) {
            isCreated = false; // Error は ResourceUploader が出す
        }
        if (!isCreated) {
            return std::nullopt;
        }
        return set;
    }
} // namespace Engine
