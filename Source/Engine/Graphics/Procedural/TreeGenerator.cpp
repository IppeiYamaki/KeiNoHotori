#include "Engine/Graphics/Procedural/TreeGenerator.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "Engine/Graphics/Procedural/TreeBuild.h"

namespace Engine {
    namespace {
        /// @brief FNV-1a（32 ビット）を bytes に続けてかける。
        [[nodiscard]] std::uint32_t Fnv1a(const void* data, std::size_t size, std::uint32_t hash) {
            const auto* bytes = static_cast<const std::uint8_t*>(data);
            for (std::size_t i = 0; i < size; ++i) {
                hash ^= bytes[i];
                hash *= 16777619u;
            }
            return hash;
        }

        /// @brief 枯れる三角形のうち、年齢 age でまだ生きている数（枯れる年齢の遅い順なので、先頭から続く。2 分探索）。
        [[nodiscard]] std::uint32_t CountAlive(const std::vector<float>& deaths, float age) {
            std::size_t lo = 0;
            std::size_t hi = deaths.size();
            while (lo < hi) {
                const std::size_t mid = (lo + hi) / 2;
                if (deaths[mid] + kTreeDieSpan > age) {
                    lo = mid + 1;
                }
                else {
                    hi = mid;
                }
            }
            return static_cast<std::uint32_t>(lo);
        }
    } // namespace

    TreeModelData GenerateTree(const TreeType& type, std::uint32_t seed, const TreeGenerateOptions& options) {
        TreeBuildState state(type, seed);
        state.m_groundHeight = options.m_groundHeight;
        BuildTreeStructure(state);
        TreeModelData model;
        for (std::size_t lod = 0; lod < kTreeLodCount; ++lod) {
            if (options.m_buildLods[lod]) {
                model.m_lods[lod] = BuildTreeMeshLod(state, static_cast<std::uint32_t>(lod));
            }
        }
        // 骨組み（値ごとの並び）
        const TreeSkeleton& skeleton = state.m_skeleton;
        const auto count = static_cast<std::size_t>(skeleton.GetCount());
        TreeSkeletonData& data = model.m_skeleton;
        data.m_positions.reserve(count);
        for (std::int32_t i = 0; i < skeleton.GetCount(); ++i) {
            data.m_positions.push_back(skeleton.GetPosition(i).ToFloat());
        }
        data.m_parents = skeleton.m_parent;
        data.m_flags = skeleton.m_flag;
        data.m_radii = state.m_radius;
        data.m_growStart.reserve(count);
        data.m_growEnd.reserve(count);
        data.m_death.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            data.m_growStart.push_back(static_cast<float>(state.m_timeline.m_start[i]));
            data.m_growEnd.push_back(static_cast<float>(state.m_timeline.m_end[i]));
            data.m_death.push_back(static_cast<float>(state.m_timeline.m_death[i]));
        }
        data.m_chainOf = state.m_structure.m_chainOf;
        data.m_continue = state.m_structure.m_continue;
        data.m_chainOrder.reserve(state.m_structure.m_chains.size());
        for (const TreeChain& chain : state.m_structure.m_chains) {
            data.m_chainOrder.push_back(static_cast<std::uint8_t>(std::min(chain.m_order, 255)));
        }
        // 数と外箱（年齢 1 の形。若木の下枝は入れない。y の最小は 0 から（根があれば、地面の下の根の節まで））
        TreeStats& stats = model.m_stats;
        stats.m_nodeCount = static_cast<std::uint32_t>(count);
        stats.m_chainCount = static_cast<std::uint32_t>(state.m_structure.m_chains.size());
        stats.m_removedNodeCount = state.m_removedNodeCount;
        stats.m_leafCount = static_cast<std::uint32_t>(state.m_leaves.size());
        stats.m_flowerCount = static_cast<std::uint32_t>(state.m_flowers.size());
        stats.m_tipRadius = state.m_tipRadius;
        constexpr double kInfinity = std::numeric_limits<double>::infinity();
        TreeVec boundsMin{ kInfinity, 0.0, kInfinity };
        TreeVec boundsMax{ -kInfinity, -kInfinity, -kInfinity };
        const auto include = [&](const TreeVec& p) {
            boundsMin = { std::min(boundsMin.x, p.x), std::min(boundsMin.y, p.y), std::min(boundsMin.z, p.z) };
            boundsMax = { std::max(boundsMax.x, p.x), std::max(boundsMax.y, p.y), std::max(boundsMax.z, p.z) };
        };
        for (std::int32_t i = 1; i < skeleton.GetCount(); ++i) {
            if (state.m_children[static_cast<std::size_t>(i)].empty()) {
                ++stats.m_tipCount;
            }
            if (skeleton.IsJuvenile(i)) {
                ++stats.m_juvenileNodeCount;
                continue;
            }
            include(skeleton.GetPosition(i));
        }
        for (const TreeCard& leaf : state.m_leaves) {
            if (leaf.m_death >= kTreeNever) {
                include(leaf.m_center);
            }
        }
        if (!std::isfinite(boundsMin.x)) {
            boundsMin = { -0.5, 0.0, -0.5 };
            boundsMax = { 0.5, 1.0, 0.5 };
        }
        stats.m_boundsMin = boundsMin.ToFloat();
        stats.m_boundsMax = boundsMax.ToFloat();
        stats.m_height = boundsMax.y;
        stats.m_crownWidth = std::max(boundsMax.x - boundsMin.x, boundsMax.z - boundsMin.z);
        return model;
    }

    TreeDrawCounts ComputeTreeDrawCounts(const TreeMeshLod& mesh, float age) {
        TreeDrawCounts counts;
        counts.m_barkIndexCount = mesh.m_barkAliveIndexCount + CountAlive(mesh.m_barkDeaths, age) * 3;
        counts.m_cardIndexCount = mesh.m_cardAliveIndexCount + CountAlive(mesh.m_cardDeaths, age) * 3;
        return counts;
    }

    Vector3 ComputeTreeGrownPosition(const TreeVertex& vertex, float age, float growExponent) {
        const double a = age;
        const double t0 = vertex.m_growStart;
        const double t1 = vertex.m_growEnd;
        const double death = vertex.m_death;
        double g = t1 > t0 ? TreeClamp01((a - t0) / (t1 - t0)) : (a >= t0 ? 1.0 : 0.0);
        g *= 1.0 - TreeClamp01((a - death) / kTreeDieSpan);
        double s = g;
        if (vertex.m_kind == static_cast<float>(static_cast<std::uint8_t>(TreeVertexKind::Bark))) {
            const double end = std::min(death, 1.0);
            const double w = a >= end ? 1.0 : TreeClamp01((a - t1) / std::max(1e-6, end - t1));
            s = g * std::max(static_cast<double>(vertex.m_tipFraction), std::pow(w, static_cast<double>(growExponent)));
        }
        // 試作と同じく、float の欄を double にしてから計算する
        const auto grow = [&](double anchor, double center, double offset) { return static_cast<float>(anchor + (center - anchor) * g + offset * s); };
        return Vector3(grow(vertex.m_anchor.x, vertex.m_center.x, vertex.m_offset.x), grow(vertex.m_anchor.y, vertex.m_center.y, vertex.m_offset.y),
            grow(vertex.m_anchor.z, vertex.m_center.z, vertex.m_offset.z));
    }

    std::uint32_t HashTreeMeshLod(const TreeMeshLod& mesh) {
        std::uint32_t hash = 0x811c9dc5u;
        hash = Fnv1a(mesh.m_vertices.data(), mesh.m_vertices.size() * sizeof(TreeVertex), hash);
        hash = Fnv1a(mesh.m_indices.data(), mesh.m_indices.size() * sizeof(std::uint32_t), hash);
        return hash;
    }
} // namespace Engine
