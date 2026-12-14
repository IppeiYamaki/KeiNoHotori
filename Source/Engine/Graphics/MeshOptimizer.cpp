#include "Engine/Graphics/MeshOptimizer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace Engine {
    namespace {
        // 三角形の順の点の付け方（どの値も自分で決めた値。GPU の頂点キャッシュの大きさは決まっていないので、少し大きめの 32 で並べる）
        constexpr std::uint32_t kOptimizeCacheSize = 32;   ///< 並べるときに覚える、新しく使った頂点の数
        constexpr float kLastTriangleScore = 0.75f;        ///< 直前の三角形の 3 頂点の点（すぐ次に同じ頂点を使っても、キャッシュの外れは減らない）
        constexpr float kCacheDecayPower = 1.5f;           ///< キャッシュの中の古さで点を下げる曲がり方
        constexpr float kValenceBoostScale = 2.0f;         ///< 残りの三角形の少ない頂点を先に使い切る点の大きさ
        constexpr float kValenceBoostPower = 0.5f;         ///< 同じ曲がり方

        /// @brief 残りの三角形の数の点を前もって計算しておく数（これより多い残りは、その場で計算する。ふつうの形の頂点は 4〜8 個の三角形で使われる）。
        constexpr std::uint32_t kValenceTableSize = 32;

        /// @brief 頂点の点の表（キャッシュの中の位置ごとと、残りの三角形の数ごと）。三角形 1 つを出すたびにキャッシュの頂点の点を付け直すので、std::pow を毎回
        ///        呼ばずに表から引く（OptimizeVertexCacheOrder の呼び出しごとに 1 回作る。値は前もって計算しない形と同じ）。
        class VertexScoreTable final {
        public:
            VertexScoreTable() {
                const float scale = 1.0f / static_cast<float>(kOptimizeCacheSize - 3);
                for (std::uint32_t position = 0; position < kOptimizeCacheSize; ++position) {
                    m_cache[position] = position < 3 ? kLastTriangleScore : std::pow(1.0f - static_cast<float>(position - 3) * scale, kCacheDecayPower);
                }
                for (std::uint32_t remaining = 1; remaining < kValenceTableSize; ++remaining) {
                    m_valence[remaining] = ComputeValenceBoost(remaining);
                }
            }

            /// @brief 頂点の点（キャッシュの中の位置（無ければ -1）と、残りの三角形の数から）。
            [[nodiscard]] float GetScore(int cachePosition, std::uint32_t remainingTriangles) const {
                if (remainingTriangles == 0) {
                    return -1.0f; // 使い切った頂点は、どの三角形の点にも入らない
                }
                const float score = cachePosition >= 0 ? m_cache[static_cast<std::size_t>(cachePosition)] : 0.0f;
                return score + (remainingTriangles < kValenceTableSize ? m_valence[remainingTriangles] : ComputeValenceBoost(remainingTriangles));
            }

        private:
            /// @brief 残りの三角形の少ない頂点を先に使い切るための点。
            [[nodiscard]] static float ComputeValenceBoost(std::uint32_t remainingTriangles) {
                return kValenceBoostScale * std::pow(static_cast<float>(remainingTriangles), -kValenceBoostPower);
            }

            std::array<float, kOptimizeCacheSize> m_cache{};  ///< キャッシュの中の位置ごとの点
            std::array<float, kValenceTableSize> m_valence{}; ///< 残りの三角形の数ごとの点（0 は使わない）
        };

        /// @brief サブメッシュの範囲（インデックスの頭と数）が、インデックスの中に収まり、3 の倍数で、互いに重ならないか。
        [[nodiscard]] bool AreSubMeshRangesUsable(std::span<const SubMesh> subMeshes, std::size_t indexCount) {
            std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;
            ranges.reserve(subMeshes.size());
            for (const SubMesh& subMesh : subMeshes) {
                if (subMesh.m_indexCount % 3 != 0 || static_cast<std::size_t>(subMesh.m_startIndex) + subMesh.m_indexCount > indexCount) {
                    return false;
                }
                if (subMesh.m_indexCount > 0) {
                    ranges.emplace_back(subMesh.m_startIndex, subMesh.m_indexCount);
                }
            }
            std::ranges::sort(ranges);
            for (std::size_t i = 1; i < ranges.size(); ++i) {
                if (ranges[i - 1].first + ranges[i - 1].second > ranges[i].first) {
                    return false;
                }
            }
            return true;
        }
    } // namespace

    VertexCacheStats ComputeVertexCacheStats(std::span<const std::uint32_t> indices, std::uint32_t vertexCount, std::uint32_t cacheSize) {
        VertexCacheStats stats;
        stats.m_triangleCount = static_cast<std::uint32_t>(indices.size() / 3);
        std::vector<std::uint32_t> lastUse(vertexCount, 0); // 最後に入った時の通し番号 + 1（0 は一度も入っていない）
        std::vector<bool> isUsed(vertexCount, false);
        std::uint32_t pushCount = 0; // キャッシュに入れた数（FIFO の通し番号）
        for (const std::uint32_t index : indices) {
            if (index >= vertexCount) {
                continue;
            }
            if (!isUsed[index]) {
                isUsed[index] = true;
                ++stats.m_vertexCount;
            }
            // FIFO: 最後に入れてから cacheSize 個より多く入れたら、追い出された
            const bool isInCache = lastUse[index] != 0 && pushCount - (lastUse[index] - 1) <= cacheSize && cacheSize > 0;
            if (!isInCache) {
                ++stats.m_missCount;
                ++pushCount;
                lastUse[index] = pushCount;
            }
        }
        stats.m_acmr = stats.m_triangleCount > 0 ? static_cast<float>(stats.m_missCount) / static_cast<float>(stats.m_triangleCount) : 0.0f;
        stats.m_atvr = stats.m_vertexCount > 0 ? static_cast<float>(stats.m_missCount) / static_cast<float>(stats.m_vertexCount) : 0.0f;
        return stats;
    }

    std::vector<std::uint32_t> OptimizeVertexCacheOrder(std::span<const std::uint32_t> indices, std::uint32_t vertexCount) {
        if (indices.size() % 3 != 0 || std::ranges::any_of(indices, [vertexCount](std::uint32_t index) { return index >= vertexCount; })) {
            return {};
        }
        const std::size_t triangleCount = indices.size() / 3;
        if (triangleCount <= 1) {
            return std::vector<std::uint32_t>(indices.begin(), indices.end());
        }
        // 範囲の中で使う頂点だけに、詰めた番号を振る（大きな Mesh の小さなサブメッシュでも、頂点の数の分を回さない）
        std::vector<std::uint32_t> localOf(vertexCount, kMeshOptimizerUnusedVertex);
        std::vector<std::uint32_t> localIndices(indices.size());
        std::uint32_t localCount = 0;
        for (std::size_t i = 0; i < indices.size(); ++i) {
            std::uint32_t& local = localOf[indices[i]];
            if (local == kMeshOptimizerUnusedVertex) {
                local = localCount++;
            }
            localIndices[i] = local;
        }
        // 頂点ごとの三角形の表（詰めた並び。頭から「残りの三角形の数」個が、まだ出していない三角形）
        std::vector<std::uint32_t> remaining(localCount, 0);
        for (const std::uint32_t local : localIndices) {
            ++remaining[local];
        }
        std::vector<std::uint32_t> adjacencyStart(localCount + 1, 0);
        for (std::uint32_t v = 0; v < localCount; ++v) {
            adjacencyStart[v + 1] = adjacencyStart[v] + remaining[v];
        }
        std::vector<std::uint32_t> adjacency(localIndices.size());
        {
            std::vector<std::uint32_t> fill(adjacencyStart.begin(), adjacencyStart.end() - 1);
            for (std::size_t t = 0; t < triangleCount; ++t) {
                for (std::size_t corner = 0; corner < 3; ++corner) {
                    adjacency[fill[localIndices[t * 3 + corner]]++] = static_cast<std::uint32_t>(t);
                }
            }
        }
        const VertexScoreTable scoreTable;
        std::vector<int> cachePosition(localCount, -1);
        std::vector<float> vertexScore(localCount);
        for (std::uint32_t v = 0; v < localCount; ++v) {
            vertexScore[v] = scoreTable.GetScore(-1, remaining[v]);
        }
        std::vector<float> triangleScore(triangleCount);
        std::vector<std::uint8_t> isEmitted(triangleCount, 0); // vector<bool> はビットの出し入れが重いので、バイトで持つ
        for (std::size_t t = 0; t < triangleCount; ++t) {
            triangleScore[t] = vertexScore[localIndices[t * 3]] + vertexScore[localIndices[t * 3 + 1]] + vertexScore[localIndices[t * 3 + 2]];
        }
        std::vector<std::uint32_t> result;
        result.reserve(indices.size());
        std::vector<std::uint32_t> cache;    // 新しい順（頭が一番新しい）
        std::vector<std::uint32_t> newCache; // 作り直す途中
        cache.reserve(kOptimizeCacheSize + 3);
        newCache.reserve(kOptimizeCacheSize + 3);
        // 初めの三角形は、点の一番高い物
        std::size_t best = static_cast<std::size_t>(std::distance(triangleScore.begin(), std::ranges::max_element(triangleScore)));
        std::size_t scanCursor = 0; // キャッシュの近くに候補が無いときに、まだ出していない三角形を探す位置
        for (std::size_t emitted = 0; emitted < triangleCount; ++emitted) {
            if (best == triangleCount) {
                while (scanCursor < triangleCount && isEmitted[scanCursor]) {
                    ++scanCursor;
                }
                best = scanCursor;
            }
            const std::size_t triangle = best;
            isEmitted[triangle] = 1;
            std::array<std::uint32_t, 3> corners{};
            for (std::size_t corner = 0; corner < 3; ++corner) {
                corners[corner] = localIndices[triangle * 3 + corner];
                result.push_back(indices[triangle * 3 + corner]);
            }
            // 出した三角形を、3 頂点の残りの三角形の表から外す（頭の残りの範囲から抜き、空いた所へ最後の物を寄せる）
            for (const std::uint32_t v : corners) {
                const std::uint32_t begin = adjacencyStart[v];
                const std::uint32_t end = begin + remaining[v];
                for (std::uint32_t k = begin; k < end; ++k) {
                    if (adjacency[k] == triangle) {
                        std::swap(adjacency[k], adjacency[end - 1]);
                        --remaining[v];
                        break;
                    }
                }
            }
            // キャッシュを作り直す（出した 3 頂点を頭に、前の中身を続ける。同じ頂点は 1 つ）
            newCache.clear();
            for (const std::uint32_t v : corners) {
                if (std::ranges::find(newCache, v) == newCache.end()) {
                    newCache.push_back(v);
                }
            }
            for (const std::uint32_t v : cache) {
                if (std::ranges::find(newCache, v) == newCache.end()) {
                    newCache.push_back(v);
                }
            }
            // 溢れた頂点はキャッシュの外へ
            for (std::size_t k = kOptimizeCacheSize; k < newCache.size(); ++k) {
                cachePosition[newCache[k]] = -1;
                vertexScore[newCache[k]] = scoreTable.GetScore(-1, remaining[newCache[k]]);
            }
            if (newCache.size() > kOptimizeCacheSize) {
                newCache.resize(kOptimizeCacheSize);
            }
            for (std::size_t k = 0; k < newCache.size(); ++k) {
                cachePosition[newCache[k]] = static_cast<int>(k);
                vertexScore[newCache[k]] = scoreTable.GetScore(static_cast<int>(k), remaining[newCache[k]]);
            }
            std::swap(cache, newCache);
            // キャッシュの中の頂点の、残りの三角形の点を付け直し、一番高い物を次にする
            best = triangleCount;
            float bestScore = -1.0e30f;
            for (const std::uint32_t v : cache) {
                const std::uint32_t begin = adjacencyStart[v];
                for (std::uint32_t k = begin; k < begin + remaining[v]; ++k) {
                    const std::uint32_t t = adjacency[k];
                    const float score = vertexScore[localIndices[t * 3]] + vertexScore[localIndices[t * 3 + 1]] + vertexScore[localIndices[t * 3 + 2]];
                    triangleScore[t] = score;
                    if (score > bestScore) {
                        bestScore = score;
                        best = t;
                    }
                }
            }
        }
        return result;
    }

    std::uint32_t BuildVertexFetchRemap(std::span<const std::uint32_t> indices, std::uint32_t vertexCount, std::vector<std::uint32_t>& remap) {
        remap.assign(vertexCount, kMeshOptimizerUnusedVertex);
        std::uint32_t next = 0;
        for (const std::uint32_t index : indices) {
            if (index < vertexCount && remap[index] == kMeshOptimizerUnusedVertex) {
                remap[index] = next++;
            }
        }
        return next;
    }

    bool OptimizeMeshForGpu(MeshSourceData& source, MeshOptimizeStats* stats) {
        if (!source.m_skinWeights.empty() || source.m_skeleton != nullptr || source.m_morphs != nullptr) {
            return false;
        }
        const auto vertexCount = static_cast<std::uint32_t>(source.m_vertices.size());
        if (source.m_indices.empty() || source.m_indices.size() % 3 != 0 || source.m_vertices.size() != vertexCount ||
            std::ranges::any_of(source.m_indices, [vertexCount](std::uint32_t index) { return index >= vertexCount; }) ||
            (!source.m_outlineScales.empty() && source.m_outlineScales.size() != source.m_vertices.size()) ||
            !AreSubMeshRangesUsable(source.m_subMeshes, source.m_indices.size())) {
            return false; // 材料の誤りは TryPrepareMeshData が Error を出す
        }
        if (stats != nullptr) {
            stats->m_before = ComputeVertexCacheStats(source.m_indices, vertexCount);
            stats->m_vertexCountBefore = vertexCount;
        }
        // 1. サブメッシュごとに三角形の順を並べ替える（範囲の外のインデックスは、そのまま）。並べ替えで外れが増える範囲（前から良い順の物）は、元の順に戻す
        for (const SubMesh& subMesh : source.m_subMeshes) {
            if (subMesh.m_indexCount < 6) {
                continue;
            }
            const std::span<std::uint32_t> range(source.m_indices.data() + subMesh.m_startIndex, subMesh.m_indexCount);
            const std::vector<std::uint32_t> ordered = OptimizeVertexCacheOrder(range, vertexCount);
            if (ordered.size() == range.size() &&
                ComputeVertexCacheStats(ordered, vertexCount).m_missCount < ComputeVertexCacheStats(range, vertexCount).m_missCount) {
                std::ranges::copy(ordered, range.begin());
            }
        }
        // 2. 頂点を初めて使う順に並べ直す（使われない頂点は落とす）
        std::vector<std::uint32_t> remap;
        const std::uint32_t usedCount = BuildVertexFetchRemap(source.m_indices, vertexCount, remap);
        std::vector<VertexPositionNormalTexture> vertices(usedCount);
        std::vector<float> outlineScales(source.m_outlineScales.empty() ? 0 : usedCount);
        for (std::uint32_t old = 0; old < vertexCount; ++old) {
            const std::uint32_t moved = remap[old];
            if (moved == kMeshOptimizerUnusedVertex) {
                continue;
            }
            vertices[moved] = source.m_vertices[old];
            if (!outlineScales.empty()) {
                outlineScales[moved] = source.m_outlineScales[old];
            }
        }
        for (std::uint32_t& index : source.m_indices) {
            index = remap[index];
        }
        source.m_vertices = std::move(vertices);
        source.m_outlineScales = std::move(outlineScales);
        if (stats != nullptr) {
            stats->m_after = ComputeVertexCacheStats(source.m_indices, usedCount);
            stats->m_vertexCountAfter = usedCount;
        }
        return true;
    }
} // namespace Engine
