#include "Engine/Graphics/Meshlets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 足す三角形の点の重み（小さいほど先に足す。DOD-2 の ⑨。塊の数と錐の開きを、LT12 の組 meshlets の測りで見て決めた）。
        ///        増える頂点 1 つを 1 として、法線の向きのずれ（1 - cos）と、塊の中心からの遠さ（塊の半径で割る）を足す。
        constexpr float kConeWeight = 0.5f;
        constexpr float kDistanceWeight = 0.25f;

        /// @brief 「無い」を表す三角形の番号。
        constexpr std::uint32_t kNoTriangle = std::numeric_limits<std::uint32_t>::max();

        /// @brief 作っている途中のメッシュレット（三角形の番号と頂点の番号の覚え。閉じるときに元の順に並べ直して表に書く）。
        struct OpenMeshlet {
            std::array<std::uint32_t, kMeshletMaxVertices> m_vertices{};   ///< このメッシュレットの頂点（Mesh の頂点の番号。足した順。m_vertexCount 個）
            std::array<std::uint32_t, kMeshletMaxTriangles> m_triangles{}; ///< このメッシュレットの三角形（Mesh の三角形の番号。足した順）
            std::uint32_t m_vertexCount = 0;
            std::uint32_t m_triangleCount = 0;
            Vector3 m_normalSum;   ///< 足した三角形の面の法線（長さ 1）の和
            Vector3 m_centroidSum; ///< 足した三角形の重心の和
            float m_radius = 0.0f; ///< 重心の平均から、足した三角形の重心までの距離の最大（点の目安。境界の球とは別）

            /// @brief 頂点がこの塊にあるか。頂点の数の中の番号は印の表（O(1)）で、外の番号だけ順に見る。
            [[nodiscard]] bool HasVertex(std::uint32_t vertexIndex, std::span<const std::uint32_t> vertexStamp, std::uint32_t serial) const {
                if (vertexIndex < vertexStamp.size()) {
                    return vertexStamp[vertexIndex] == serial;
                }
                for (std::uint32_t local = 0; local < m_vertexCount; ++local) {
                    if (m_vertices[local] == vertexIndex) {
                        return true;
                    }
                }
                return false;
            }
        };

        /// @brief 三角形 1 つの、先に作っておく値。
        struct TriangleInfo {
            std::array<std::uint32_t, 3> m_corners{}; ///< 頂点の番号（並べ替える前のインデックス）
            Vector3 m_normal;                         ///< 面の法線（長さ 1。つぶれた三角形は 0）
            Vector3 m_centroid;                       ///< 重心
        };

        [[nodiscard]] Vector3 PositionOf(std::span<const VertexPositionNormalTexture> vertices, std::uint32_t vertexIndex) {
            return vertexIndex < vertices.size() ? vertices[vertexIndex].m_position : Vector3{};
        }

        /// @brief 面の法線（左手系の時計回りが表。(p1 - p0) × (p2 - p0) の向き。頂点シェーダーの道の裏を消す向きと同じ）。つぶれた三角形は 0。
        [[nodiscard]] Vector3 FaceNormal(const Vector3& p0, const Vector3& p1, const Vector3& p2) {
            const Vector3 cross = (p1 - p0).Cross(p2 - p0);
            const float length = cross.Length();
            return length > 1.0e-20f && std::isfinite(length) ? cross / length : Vector3{};
        }

        /// @brief 三角形を塊に足したときに増える頂点の数（同じ番号を 2 つ以上持つ三角形は、1 つに数える）。
        [[nodiscard]] std::uint32_t CountNewVertices(const OpenMeshlet& open, const std::array<std::uint32_t, 3>& corners, std::span<const std::uint32_t> vertexStamp, std::uint32_t serial) {
            std::uint32_t count = 0;
            for (std::size_t corner = 0; corner < 3; ++corner) {
                bool isNew = !open.HasVertex(corners[corner], vertexStamp, serial);
                for (std::size_t previous = 0; isNew && previous < corner; ++previous) {
                    isNew = corners[previous] != corners[corner];
                }
                count += isNew ? 1u : 0u;
            }
            return count;
        }

        /// @brief 符号付きの 8 ビット（127 で 1）に、-127〜127 で詰める。
        [[nodiscard]] std::int32_t QuantizeSnorm8(float value) { return std::clamp(static_cast<std::int32_t>(std::lround(value * 127.0f)), -127, 127); }

        /// @brief 塊の境界（囲む球と法線の錐）を作る。
        [[nodiscard]] MeshletBounds ComputeBounds(std::span<const VertexPositionNormalTexture> vertices, std::span<const TriangleInfo> triangles, const OpenMeshlet& open) {
            MeshletBounds bounds;
            // 囲む球: 頂点の箱の中心から、一番遠い頂点まで
            Vector3 boxMin = PositionOf(vertices, open.m_vertices[0]);
            Vector3 boxMax = boxMin;
            for (std::uint32_t local = 1; local < open.m_vertexCount; ++local) {
                const Vector3 position = PositionOf(vertices, open.m_vertices[local]);
                boxMin = Vector3(std::min(boxMin.x, position.x), std::min(boxMin.y, position.y), std::min(boxMin.z, position.z));
                boxMax = Vector3(std::max(boxMax.x, position.x), std::max(boxMax.y, position.y), std::max(boxMax.z, position.z));
            }
            bounds.m_center = (boxMin + boxMax) * 0.5f;
            float radiusSquared = 0.0f;
            for (std::uint32_t local = 0; local < open.m_vertexCount; ++local) {
                radiusSquared = std::max(radiusSquared, (PositionOf(vertices, open.m_vertices[local]) - bounds.m_center).LengthSquared());
            }
            // 浮動小数の丸めで頂点が外に出ないように、少しだけ広げる
            bounds.m_radius = std::sqrt(radiusSquared) * (1.0f + 1.0e-5f) + 1.0e-6f;
            bounds.m_coneApex = bounds.m_center;
            bounds.m_packedCone = PackMeshletCone(0, 0, 0, 127); // 既定は錐を使えない（必ず描く）

            // 法線の錐: 軸は面の法線の和の向き。詰めた（8 ビットの）軸で開きと頂点を作り直すので、詰めの誤差でも消しすぎない
            Vector3 normalSum;
            for (std::uint32_t i = 0; i < open.m_triangleCount; ++i) {
                normalSum += triangles[open.m_triangles[i]].m_normal;
            }
            const float sumLength = normalSum.Length();
            if (!(sumLength > 1.0e-6f)) {
                return bounds;
            }
            const Vector3 axis = normalSum / sumLength;
            const std::int32_t qx = QuantizeSnorm8(axis.x);
            const std::int32_t qy = QuantizeSnorm8(axis.y);
            const std::int32_t qz = QuantizeSnorm8(axis.z);
            const MeshletCone decoded = UnpackMeshletCone(PackMeshletCone(qx, qy, qz, 0));
            if (decoded.m_axis.LengthSquared() == 0.0f) {
                return bounds;
            }
            float minDot = 1.0f;
            for (std::uint32_t i = 0; i < open.m_triangleCount; ++i) {
                const TriangleInfo& triangle = triangles[open.m_triangles[i]];
                if (triangle.m_normal.LengthSquared() == 0.0f) {
                    continue; // つぶれた三角形は描かれない
                }
                minDot = std::min(minDot, triangle.m_normal.Dot(decoded.m_axis));
            }
            // 開きが 90° 以上（裏が無い塊）、またはほぼ 90° の塊は、錐で試さない
            if (minDot <= 0.1f) {
                return bounds;
            }
            // 錐の頂点: どの三角形の面も、頂点より後ろ（面の表の側に頂点が無い）になる所まで、中心から軸の逆へ下げる
            float maxShift = 0.0f;
            for (std::uint32_t i = 0; i < open.m_triangleCount; ++i) {
                const TriangleInfo& triangle = triangles[open.m_triangles[i]];
                if (triangle.m_normal.LengthSquared() == 0.0f) {
                    continue;
                }
                const Vector3 p0 = PositionOf(vertices, triangle.m_corners[0]);
                maxShift = std::max(maxShift, (bounds.m_center - p0).Dot(triangle.m_normal) / triangle.m_normal.Dot(decoded.m_axis));
            }
            // 開き = sin(軸と法線の最大の角) = sqrt(1 - minDot²)。8 ビットへは切り上げ、さらに 1 段足す（消しすぎない側）
            const float cutoff = std::sqrt(std::max(0.0f, 1.0f - minDot * minDot));
            const std::int32_t qCutoff = static_cast<std::int32_t>(std::ceil(cutoff * 127.0f)) + 1;
            if (qCutoff >= 127) {
                return bounds;
            }
            bounds.m_coneApex = bounds.m_center - decoded.m_axis * (maxShift * (1.0f + 1.0e-4f) + 1.0e-5f * bounds.m_radius);
            bounds.m_packedCone = PackMeshletCone(qx, qy, qz, qCutoff);
            return bounds;
        }

        /// @brief 塊を閉じて表に書く（三角形は元の順に並べ、頂点は初めて現れた順に番号を付け直す）。並べ替えたインデックスを reordered の終わりに足す。
        void CloseMeshlet(std::span<const VertexPositionNormalTexture> vertices, std::span<const TriangleInfo> triangles, OpenMeshlet& open, MeshletData& data,
            std::vector<std::uint32_t>& reordered) {
            ENGINE_ASSERT(open.m_vertexCount > 0 && open.m_triangleCount > 0, "an open meshlet must hold at least one triangle.");
            std::sort(open.m_triangles.begin(), open.m_triangles.begin() + open.m_triangleCount);
            Meshlet meshlet;
            meshlet.m_vertexOffset = static_cast<std::uint32_t>(data.m_vertexIndices.size());
            meshlet.m_triangleOffset = static_cast<std::uint32_t>(data.m_triangles.size());
            OpenMeshlet ordered;
            ordered.m_triangleCount = open.m_triangleCount;
            for (std::uint32_t i = 0; i < open.m_triangleCount; ++i) {
                const TriangleInfo& triangle = triangles[open.m_triangles[i]];
                ordered.m_triangles[i] = open.m_triangles[i];
                std::array<std::uint32_t, 3> local{};
                for (std::size_t corner = 0; corner < 3; ++corner) {
                    const std::uint32_t vertexIndex = triangle.m_corners[corner];
                    std::uint32_t localIndex = 0;
                    while (localIndex < ordered.m_vertexCount && ordered.m_vertices[localIndex] != vertexIndex) {
                        ++localIndex;
                    }
                    if (localIndex == ordered.m_vertexCount) {
                        ENGINE_ASSERT(ordered.m_vertexCount < kMeshletMaxVertices, "a meshlet must not exceed the vertex limit.");
                        ordered.m_vertices[ordered.m_vertexCount++] = vertexIndex;
                        data.m_vertexIndices.push_back(vertexIndex);
                    }
                    local[corner] = localIndex;
                    reordered.push_back(vertexIndex);
                }
                data.m_triangles.push_back(PackMeshletTriangle(local[0], local[1], local[2]));
            }
            meshlet.m_vertexCount = ordered.m_vertexCount;
            meshlet.m_triangleCount = ordered.m_triangleCount;
            data.m_meshlets.push_back(meshlet);
            data.m_bounds.push_back(ComputeBounds(vertices, triangles, ordered));
            open = OpenMeshlet{};
        }

        /// @brief サブメッシュの範囲が重なっていないか（重なっていれば、並べ替えると別のサブメッシュの三角形が変わる）。
        [[nodiscard]] bool HasOverlappingSubMeshes(std::span<const SubMesh> subMeshes) {
            std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;
            ranges.reserve(subMeshes.size());
            for (const SubMesh& subMesh : subMeshes) {
                if (subMesh.m_indexCount > 0) {
                    ranges.emplace_back(subMesh.m_startIndex, subMesh.m_startIndex + subMesh.m_indexCount);
                }
            }
            std::sort(ranges.begin(), ranges.end());
            for (std::size_t i = 1; i < ranges.size(); ++i) {
                if (ranges[i].first < ranges[i - 1].second) {
                    return true;
                }
            }
            return false;
        }
    } // namespace

    std::uint32_t PackMeshletCone(std::int32_t axisX, std::int32_t axisY, std::int32_t axisZ, std::int32_t cutoff) noexcept {
        const auto toByte = [](std::int32_t value) { return static_cast<std::uint32_t>(static_cast<std::uint8_t>(static_cast<std::int8_t>(std::clamp(value, -127, 127)))); };
        return toByte(axisX) | (toByte(axisY) << 8) | (toByte(axisZ) << 16) | (toByte(cutoff) << 24);
    }

    MeshletCone UnpackMeshletCone(std::uint32_t packedCone) noexcept {
        const auto fromByte = [packedCone](std::uint32_t shift) { return static_cast<float>(static_cast<std::int8_t>(static_cast<std::uint8_t>((packedCone >> shift) & 0xFFu))) / 127.0f; };
        MeshletCone cone;
        const Vector3 axis(fromByte(0), fromByte(8), fromByte(16));
        const float lengthSquared = axis.LengthSquared();
        cone.m_axis = lengthSquared > 0.0f ? axis / std::sqrt(lengthSquared) : Vector3{};
        cone.m_cutoff = fromByte(24);
        return cone;
    }

    MeshletData BuildMeshlets(std::span<const VertexPositionNormalTexture> vertices, std::span<std::uint32_t> indices, std::span<const SubMesh> subMeshes) {
        MeshletData data;
        data.m_subMeshRanges.reserve(subMeshes.size());
        data.m_triangles.reserve(indices.size() / 3);
        data.m_vertexIndices.reserve(indices.size() / 2);

        // 三角形ごとの値（頂点の番号・面の法線・重心）と、頂点 → 三角形の隣の表（全部のサブメッシュで 1 回。番号は indices の三角形の順）
        const std::size_t triangleCount = indices.size() / 3;
        std::vector<TriangleInfo> triangles(triangleCount);
        std::vector<std::uint32_t> adjacencyOffsets(vertices.size() + 1, 0);
        for (std::size_t t = 0; t < triangleCount; ++t) {
            TriangleInfo& triangle = triangles[t];
            triangle.m_corners = { indices[t * 3], indices[t * 3 + 1], indices[t * 3 + 2] };
            const Vector3 p0 = PositionOf(vertices, triangle.m_corners[0]);
            const Vector3 p1 = PositionOf(vertices, triangle.m_corners[1]);
            const Vector3 p2 = PositionOf(vertices, triangle.m_corners[2]);
            triangle.m_normal = FaceNormal(p0, p1, p2);
            triangle.m_centroid = (p0 + p1 + p2) / 3.0f;
            for (const std::uint32_t vertexIndex : triangle.m_corners) {
                if (vertexIndex < vertices.size()) {
                    ++adjacencyOffsets[vertexIndex + 1];
                }
            }
        }
        for (std::size_t v = 0; v < vertices.size(); ++v) {
            adjacencyOffsets[v + 1] += adjacencyOffsets[v];
        }
        std::vector<std::uint32_t> adjacency(adjacencyOffsets.back());
        {
            std::vector<std::uint32_t> cursor(adjacencyOffsets.begin(), adjacencyOffsets.end() - 1);
            for (std::size_t t = 0; t < triangleCount; ++t) {
                for (const std::uint32_t vertexIndex : triangles[t].m_corners) {
                    if (vertexIndex < vertices.size()) {
                        adjacency[cursor[vertexIndex]++] = static_cast<std::uint32_t>(t); // 同じ番号を 2 つ持つ三角形は 2 回入る（候補で 2 回見るだけ）
                    }
                }
            }
        }

        const bool reorders = !HasOverlappingSubMeshes(subMeshes);
        std::vector<std::uint8_t> isEmitted(triangleCount, 0);
        std::vector<std::uint32_t> candidateStamp(triangleCount, kNoTriangle); // 今の塊の候補に入れた印（塊の番号）
        std::vector<std::uint32_t> vertexStamp(vertices.size(), kNoTriangle);  // 今の塊に入れた頂点の印（塊の番号）
        std::uint32_t meshletSerial = 0;
        std::vector<std::uint32_t> candidates;
        std::vector<std::uint32_t> reordered;
        for (const SubMesh& subMesh : subMeshes) {
            ENGINE_ASSERT(static_cast<std::size_t>(subMesh.m_startIndex) + subMesh.m_indexCount <= indices.size() && subMesh.m_indexCount % 3 == 0, "the sub-mesh range must be checked by the caller.");
            MeshletRange range{ static_cast<std::uint32_t>(data.m_meshlets.size()), 0 };
            const std::uint32_t firstTriangle = subMesh.m_startIndex / 3;
            const std::uint32_t endTriangle = firstTriangle + subMesh.m_indexCount / 3;
            // 重なるサブメッシュ（並べ替えない形）では、ほかのサブメッシュが使った三角形もこのサブメッシュで使う
            if (!reorders) {
                std::fill(isEmitted.begin() + firstTriangle, isEmitted.begin() + endTriangle, std::uint8_t{ 0 });
            }
            reordered.clear();
            reordered.reserve(subMesh.m_indexCount);
            const auto inRange = [&](std::uint32_t t) { return t >= firstTriangle && t < endTriangle && isEmitted[t] == 0; };
            std::uint32_t seedCursor = firstTriangle;
            OpenMeshlet open;
            std::uint32_t seed = kNoTriangle;
            for (;;) {
                // 塊の種: 前の塊の候補のうち、残っている物（隣を続ける）。無ければ元の順で次の三角形
                if (seed == kNoTriangle) {
                    while (seedCursor < endTriangle && isEmitted[seedCursor] != 0) {
                        ++seedCursor;
                    }
                    if (seedCursor == endTriangle) {
                        break;
                    }
                    seed = seedCursor;
                }
                candidates.clear();
                const std::uint32_t serial = meshletSerial++;
                std::uint32_t next = seed;
                while (next != kNoTriangle) {
                    // 足す
                    const TriangleInfo& added = triangles[next];
                    isEmitted[next] = 1;
                    open.m_triangles[open.m_triangleCount++] = next;
                    for (const std::uint32_t vertexIndex : added.m_corners) {
                        if (!open.HasVertex(vertexIndex, vertexStamp, serial)) {
                            open.m_vertices[open.m_vertexCount++] = vertexIndex;
                            // 新しい頂点の隣の三角形を候補に入れる
                            if (vertexIndex < vertices.size()) {
                                vertexStamp[vertexIndex] = serial;
                                for (std::uint32_t a = adjacencyOffsets[vertexIndex]; a < adjacencyOffsets[vertexIndex + 1]; ++a) {
                                    const std::uint32_t neighbor = adjacency[a];
                                    if (inRange(neighbor) && candidateStamp[neighbor] != serial) {
                                        candidateStamp[neighbor] = serial;
                                        candidates.push_back(neighbor);
                                    }
                                }
                            }
                        }
                    }
                    open.m_normalSum += added.m_normal;
                    open.m_centroidSum += added.m_centroid;
                    const Vector3 center = open.m_centroidSum / static_cast<float>(open.m_triangleCount);
                    open.m_radius = std::max(open.m_radius, (added.m_centroid - center).Length());
                    if (open.m_triangleCount == kMeshletMaxTriangles) {
                        break;
                    }
                    // 次: 候補のうち、入る物で点が一番小さい物（同じ点なら元の順で前）
                    const float normalLength = open.m_normalSum.Length();
                    const Vector3 axis = normalLength > 1.0e-6f ? open.m_normalSum / normalLength : Vector3{};
                    const float radius = std::max(open.m_radius, 1.0e-6f);
                    next = kNoTriangle;
                    float bestScore = std::numeric_limits<float>::max();
                    std::size_t write = 0;
                    for (std::size_t c = 0; c < candidates.size(); ++c) {
                        const std::uint32_t candidate = candidates[c];
                        if (isEmitted[candidate] != 0) {
                            continue; // 足した物は候補から外す
                        }
                        candidates[write++] = candidate;
                        const TriangleInfo& triangle = triangles[candidate];
                        const std::uint32_t newVertices = CountNewVertices(open, triangle.m_corners, vertexStamp, serial);
                        if (open.m_vertexCount + newVertices > kMeshletMaxVertices) {
                            continue;
                        }
                        const float coneCost = triangle.m_normal.LengthSquared() > 0.0f && axis.LengthSquared() > 0.0f ? 1.0f - triangle.m_normal.Dot(axis) : 0.0f;
                        const float distanceCost = (triangle.m_centroid - center).Length() / radius;
                        const float score = static_cast<float>(newVertices) + kConeWeight * coneCost + kDistanceWeight * std::min(distanceCost, 4.0f);
                        if (score < bestScore || (score == bestScore && candidate < next)) {
                            bestScore = score;
                            next = candidate;
                        }
                    }
                    candidates.resize(write);
                }
                // 閉じる。次の塊の種は、この塊の候補で残った物のうち元の順で一番前（隣を続ける）
                seed = kNoTriangle;
                for (const std::uint32_t candidate : candidates) {
                    if (isEmitted[candidate] == 0 && candidate < seed) {
                        seed = candidate;
                    }
                }
                CloseMeshlet(vertices, triangles, open, data, reordered);
            }
            range.m_count = static_cast<std::uint32_t>(data.m_meshlets.size()) - range.m_first;
            data.m_subMeshRanges.push_back(range);
            if (reorders) {
                ENGINE_ASSERT(reordered.size() == subMesh.m_indexCount, "every triangle of the sub-mesh must be in exactly one meshlet.");
                std::copy(reordered.begin(), reordered.end(), indices.begin() + subMesh.m_startIndex);
            }
        }
        return data;
    }
} // namespace Engine
