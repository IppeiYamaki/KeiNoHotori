#include "Engine/Graphics/Terrain/TerrainChunkMesh.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <vector>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 塊の縁の帯（スカート）の 4 辺。外から見て右の向きに縁の頂点を並べる（帯の三角形が外向きを表にする）。
        enum class ChunkEdge : std::uint8_t {
            South, ///< z が最小の辺（外は −Z。x の増える順）
            East,  ///< x が最大の辺（外は +X。z の増える順）
            North, ///< z が最大の辺（外は +Z。x の減る順）
            West,  ///< x が最小の辺（外は −X。z の減る順）
        };

        /// @brief 1 つの軸の、その段の点の番号（first から step ごと。終わりの first + count は、間隔に合わなくても必ず入れる。小さい順）。
        [[nodiscard]] std::vector<std::uint32_t> MakeAxisSamples(std::uint32_t first, std::uint32_t count, std::uint32_t step) {
            std::vector<std::uint32_t> samples;
            samples.reserve(count / step + 2);
            for (std::uint32_t offset = 0; offset < count; offset += step) {
                samples.push_back(first + offset);
            }
            samples.push_back(first + count);
            return samples;
        }

        /// @brief 縁の上の点の番号 position の高さを、その段の点（samples。小さい順）の間で線形に補間する。
        template <class HeightAt> [[nodiscard]] float InterpolateAlongAxis(const std::vector<std::uint32_t>& samples, std::uint32_t position, const HeightAt& heightAt) {
            const auto upper = std::upper_bound(samples.begin(), samples.end(), position);
            if (upper == samples.end()) {
                return heightAt(samples.back());
            }
            if (upper == samples.begin()) {
                return heightAt(samples.front());
            }
            const std::uint32_t a = *(upper - 1);
            const std::uint32_t b = *upper;
            const float t = static_cast<float>(position - a) / static_cast<float>(b - a);
            const float heightA = heightAt(a);
            return heightA + t * (heightAt(b) - heightA);
        }

        /// @brief 1 辺の帯の深さ（この段の縁と、ほかのどの段の縁との高さの差の最大 + 枡の大きさ）。隣の塊の段がどれでも、高い側の帯が隙間に届く。
        /// @param isAlongX 辺が x の向きか（South と North）
        /// @param fixed    辺の、動かない方の軸の点の番号
        [[nodiscard]] float ComputeSkirtDepth(const TerrainHeightField& field, bool isAlongX, std::uint32_t fixed, std::uint32_t first, std::uint32_t count, std::uint32_t lod) {
            const auto heightAt = [&](std::uint32_t position) { return isAlongX ? field.GetSample(position, fixed) : field.GetSample(fixed, position); };
            const std::vector<std::uint32_t> own = MakeAxisSamples(first, count, 1u << lod);
            float maxDifference = 0.0f;
            for (std::uint32_t other = 0; other < kTerrainLodCount; ++other) {
                if (other == lod) {
                    continue;
                }
                const std::vector<std::uint32_t> samples = MakeAxisSamples(first, count, 1u << other);
                // 2 つの折れ線の差の最大は、どちらかの点の上にある（どの段の点も、一番細かい点の部分なので、一番細かい点を全部見る）
                for (std::uint32_t position = first; position <= first + count; ++position) {
                    maxDifference = std::max(maxDifference, std::fabs(InterpolateAlongAxis(own, position, heightAt) - InterpolateAlongAxis(samples, position, heightAt)));
                }
            }
            return maxDifference + field.GetCellSize();
        }

        /// @brief 点 (x, z) の法線（間隔 step の中心差分。地形の縁では片側の差分）。
        [[nodiscard]] Vector3 ComputeSampleNormal(const TerrainHeightField& field, std::uint32_t x, std::uint32_t z, std::uint32_t step) {
            const std::uint32_t left = x >= step ? x - step : 0;
            const std::uint32_t right = std::min(x + step, field.GetSampleCountX() - 1);
            const std::uint32_t back = z >= step ? z - step : 0;
            const std::uint32_t front = std::min(z + step, field.GetSampleCountZ() - 1);
            const float slopeX = (field.GetSample(right, z) - field.GetSample(left, z)) / (static_cast<float>(right - left) * field.GetCellSize());
            const float slopeZ = (field.GetSample(x, front) - field.GetSample(x, back)) / (static_cast<float>(front - back) * field.GetCellSize());
            return Vector3(-slopeX, 1.0f, -slopeZ).Normalized();
        }
    } // namespace

    namespace {
        /// @brief 塊の 1 辺の枡の数を確かめる（選べない値は、アサートで止め、既定の数にする）。
        [[nodiscard]] std::uint32_t ResolveChunkCellCount(std::uint32_t chunkCellCount) {
            const bool isValid = IsValidTerrainChunkCellCount(chunkCellCount);
            ENGINE_ASSERT(isValid, "Terrain chunk cell count must be a multiple of kTerrainMinChunkCellCount between kTerrainMinChunkCellCount and kTerrainMaxChunkCellCount.");
            return isValid ? chunkCellCount : kTerrainChunkCellCount;
        }
    } // namespace

    std::uint32_t GetTerrainChunkCountX(const TerrainHeightField& field, std::uint32_t chunkCellCount) {
        const std::uint32_t cellCount = ResolveChunkCellCount(chunkCellCount);
        return (field.GetCellCountX() + cellCount - 1) / cellCount;
    }

    std::uint32_t GetTerrainChunkCountZ(const TerrainHeightField& field, std::uint32_t chunkCellCount) {
        const std::uint32_t cellCount = ResolveChunkCellCount(chunkCellCount);
        return (field.GetCellCountZ() + cellCount - 1) / cellCount;
    }

    std::optional<TerrainChunkBounds> TryGetTerrainChunkBounds(const TerrainHeightField& field, std::uint32_t chunkX, std::uint32_t chunkZ, std::uint32_t chunkCellCount) {
        const std::uint32_t cellCount = ResolveChunkCellCount(chunkCellCount);
        if (chunkX >= GetTerrainChunkCountX(field, cellCount) || chunkZ >= GetTerrainChunkCountZ(field, cellCount)) {
            return std::nullopt;
        }
        TerrainChunkBounds bounds;
        bounds.m_firstCellX = chunkX * cellCount;
        bounds.m_firstCellZ = chunkZ * cellCount;
        bounds.m_cellCountX = std::min(cellCount, field.GetCellCountX() - bounds.m_firstCellX);
        bounds.m_cellCountZ = std::min(cellCount, field.GetCellCountZ() - bounds.m_firstCellZ);
        float minHeight = field.GetSample(bounds.m_firstCellX, bounds.m_firstCellZ);
        float maxHeight = minHeight;
        for (std::uint32_t z = bounds.m_firstCellZ; z <= bounds.m_firstCellZ + bounds.m_cellCountZ; ++z) {
            for (std::uint32_t x = bounds.m_firstCellX; x <= bounds.m_firstCellX + bounds.m_cellCountX; ++x) {
                const float height = field.GetSample(x, z);
                minHeight = std::min(minHeight, height);
                maxHeight = std::max(maxHeight, height);
            }
        }
        const float cellSize = field.GetCellSize();
        bounds.m_min = Vector3(static_cast<float>(bounds.m_firstCellX) * cellSize, minHeight, static_cast<float>(bounds.m_firstCellZ) * cellSize);
        bounds.m_max = Vector3(static_cast<float>(bounds.m_firstCellX + bounds.m_cellCountX) * cellSize, maxHeight,
            static_cast<float>(bounds.m_firstCellZ + bounds.m_cellCountZ) * cellSize);
        return bounds;
    }

    std::optional<MeshSourceData> TryBuildTerrainChunkMesh(const TerrainHeightField& field, std::uint32_t chunkX, std::uint32_t chunkZ, std::uint32_t lod,
        std::uint32_t chunkCellCount) {
        const std::uint32_t cellCount = ResolveChunkCellCount(chunkCellCount);
        const std::optional<TerrainChunkBounds> bounds = TryGetTerrainChunkBounds(field, chunkX, chunkZ, cellCount);
        if (!bounds || lod >= kTerrainLodCount) {
            ENGINE_LOG_ERROR(std::format("failed: terrain chunk ({}, {}) LOD {} is out of range (chunks {} x {}, LODs {}).", chunkX, chunkZ, lod,
                GetTerrainChunkCountX(field, cellCount), GetTerrainChunkCountZ(field, cellCount), kTerrainLodCount));
            return std::nullopt;
        }
        const std::uint32_t step = 1u << lod;
        const std::vector<std::uint32_t> samplesX = MakeAxisSamples(bounds->m_firstCellX, bounds->m_cellCountX, step);
        const std::vector<std::uint32_t> samplesZ = MakeAxisSamples(bounds->m_firstCellZ, bounds->m_cellCountZ, step);
        const auto columns = static_cast<std::uint32_t>(samplesX.size());
        const auto rows = static_cast<std::uint32_t>(samplesZ.size());
        const float cellSize = field.GetCellSize();
        const float sizeX = field.GetSizeX();
        const float sizeZ = field.GetSizeZ();

        MeshSourceData source;
        const std::size_t skirtVertexCount = 2 * static_cast<std::size_t>(columns + rows);
        source.m_vertices.reserve(static_cast<std::size_t>(columns) * rows + skirtVertexCount);
        source.m_indices.reserve(static_cast<std::size_t>(columns - 1) * (rows - 1) * 6 + static_cast<std::size_t>(columns + rows - 2) * 2 * 6);
        // 地面の頂点（z の行ごとに x の順）
        for (const std::uint32_t z : samplesZ) {
            for (const std::uint32_t x : samplesX) {
                const float positionX = static_cast<float>(x) * cellSize;
                const float positionZ = static_cast<float>(z) * cellSize;
                source.m_vertices.push_back({ Vector3(positionX, field.GetSample(x, z), positionZ), ComputeSampleNormal(field, x, z, step),
                    Vector2(positionX / sizeX, positionZ / sizeZ) });
            }
        }
        // 地面の三角形（枡ごとに (00, 01, 11) と (00, 11, 10)。上から見て時計回り）
        for (std::uint32_t row = 0; row + 1 < rows; ++row) {
            for (std::uint32_t column = 0; column + 1 < columns; ++column) {
                const std::uint32_t i00 = row * columns + column;
                const std::uint32_t i10 = i00 + 1;
                const std::uint32_t i01 = i00 + columns;
                const std::uint32_t i11 = i01 + 1;
                for (const std::uint32_t index : { i00, i01, i11, i00, i11, i10 }) {
                    source.m_indices.push_back(index);
                }
            }
        }
        // 4 辺の帯（縁の頂点を外から見て右の向きに並べ、帯の頂点を下へ置き、(縁 k, 縁 k+1, 帯 k+1) と (縁 k, 帯 k+1, 帯 k) を外向きの表で足す）
        for (const ChunkEdge edge : { ChunkEdge::South, ChunkEdge::East, ChunkEdge::North, ChunkEdge::West }) {
            std::vector<std::uint32_t> edgeVertices;
            float depth = 0.0f;
            switch (edge) {
            case ChunkEdge::South:
                for (std::uint32_t column = 0; column < columns; ++column) {
                    edgeVertices.push_back(column);
                }
                depth = ComputeSkirtDepth(field, true, samplesZ.front(), bounds->m_firstCellX, bounds->m_cellCountX, lod);
                break;
            case ChunkEdge::East:
                for (std::uint32_t row = 0; row < rows; ++row) {
                    edgeVertices.push_back(row * columns + columns - 1);
                }
                depth = ComputeSkirtDepth(field, false, samplesX.back(), bounds->m_firstCellZ, bounds->m_cellCountZ, lod);
                break;
            case ChunkEdge::North:
                for (std::uint32_t column = columns; column-- > 0;) {
                    edgeVertices.push_back((rows - 1) * columns + column);
                }
                depth = ComputeSkirtDepth(field, true, samplesZ.back(), bounds->m_firstCellX, bounds->m_cellCountX, lod);
                break;
            case ChunkEdge::West:
                for (std::uint32_t row = rows; row-- > 0;) {
                    edgeVertices.push_back(row * columns);
                }
                depth = ComputeSkirtDepth(field, false, samplesX.front(), bounds->m_firstCellZ, bounds->m_cellCountZ, lod);
                break;
            }
            const auto firstSkirt = static_cast<std::uint32_t>(source.m_vertices.size());
            for (const std::uint32_t edgeIndex : edgeVertices) {
                VertexPositionNormalTexture skirt = source.m_vertices[edgeIndex];
                skirt.m_position.y -= depth;
                source.m_vertices.push_back(skirt);
            }
            for (std::uint32_t k = 0; k + 1 < edgeVertices.size(); ++k) {
                const std::uint32_t edgeA = edgeVertices[k];
                const std::uint32_t edgeB = edgeVertices[k + 1];
                const std::uint32_t skirtA = firstSkirt + k;
                const std::uint32_t skirtB = firstSkirt + k + 1;
                for (const std::uint32_t index : { edgeA, edgeB, skirtB, edgeA, skirtB, skirtA }) {
                    source.m_indices.push_back(index);
                }
            }
        }
        source.m_subMeshes.push_back(SubMesh{ "Terrain", 0, static_cast<std::uint32_t>(source.m_indices.size()) });
        return source;
    }

    float ComputeTerrainChunkDistance(const TerrainChunkBounds& bounds, const Vector3& point) {
        const float dx = std::max({ bounds.m_min.x - point.x, 0.0f, point.x - bounds.m_max.x });
        const float dy = std::max({ bounds.m_min.y - point.y, 0.0f, point.y - bounds.m_max.y });
        const float dz = std::max({ bounds.m_min.z - point.z, 0.0f, point.z - bounds.m_max.z });
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    std::uint32_t SelectTerrainChunkLod(float distance, const std::array<float, kTerrainLodCount - 1>& thresholds) {
        ENGINE_ASSERT(std::is_sorted(thresholds.begin(), thresholds.end()), "Terrain LOD thresholds must be in ascending order.");
        std::uint32_t lod = 0;
        for (std::size_t k = 0; k < thresholds.size(); ++k) {
            if ((k > 0 && thresholds[k] < thresholds[k - 1]) || !(distance >= thresholds[k])) {
                break; // 小さい順でない所から先は数えない。NaN の距離は 0 の段
            }
            lod = static_cast<std::uint32_t>(k) + 1;
        }
        return lod;
    }
} // namespace Engine
