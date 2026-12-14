// 木の形（頂点の列）を作る（試作 tree_proto.html の生成器の後半: 筒、葉と花の板、LOD2 の葉の塊、LOD ごとの形を C++ に移した物）。
#include "Engine/Graphics/Procedural/TreeBuild.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <tuple>
#include <utility>

#include "Engine/Graphics/Procedural/ProceduralRandom.h"

namespace Engine {
    namespace {
        /// @brief 板の育ちの年齢（t0、t1、枯れる年齢）。LOD2 の葉の塊は、塊の中の葉からまとめた値を渡す。
        struct CardLife {
            double m_start = 0.0;
            double m_end = 0.0;
            double m_death = kTreeNever;
        };

        /// @brief 頂点と三角形を積む（試作の MeshBuilder）。三角形は樹皮と板に分け、それぞれ「年齢 1 でも生きている物（A）」と「年齢 1 より前に枯れる物（B）」に分ける。
        class TreeMeshAccumulator final {
        public:
            TreeMeshAccumulator(std::size_t nodeCount, std::size_t chainCount, bool shouldRecordRings) {
                if (shouldRecordRings) {
                    m_mesh.m_nodeRingFirstVertex.assign(nodeCount, -1);
                    m_mesh.m_nodeFlare.assign(nodeCount, 1.0f);
                    m_mesh.m_chainRingFirstVertex.assign(chainCount, -1);
                }
            }

            [[nodiscard]] std::uint32_t GetVertexCount() const { return static_cast<std::uint32_t>(m_mesh.m_vertices.size()); }
            [[nodiscard]] TreeMeshLod& GetMesh() { return m_mesh; }

            std::uint32_t AddVertex(const TreeVertex& vertex) {
                m_mesh.m_vertices.push_back(vertex);
                return GetVertexCount() - 1;
            }

            /// @brief 三角形を足す（isCard: 板か。death: 枯れる年齢。kTreeNever なら年齢 1 でも生きている）。
            void AddTriangle(std::uint32_t a, std::uint32_t b, std::uint32_t c, bool isCard, double death) {
                if (death >= kTreeNever) {
                    std::vector<std::uint32_t>& alive = isCard ? m_cardAlive : m_barkAlive;
                    alive.insert(alive.end(), { a, b, c });
                    return;
                }
                std::vector<std::uint32_t>& dying = isCard ? m_cardDying : m_barkDying;
                dying.insert(dying.end(), { a, b, c });
                (isCard ? m_cardDyingDeaths : m_barkDyingDeaths).push_back(death);
            }

            void CountLeafTriangles(std::uint32_t count) { m_mesh.m_leafTriangleCount += count; }
            void CountFlowerTriangles(std::uint32_t count) { m_mesh.m_flowerTriangleCount += count; }

            /// @brief 添字を並べて形を仕上げる（[樹皮 A | 樹皮 B（遅い順）| 板 A | 板 B（遅い順）]）。
            [[nodiscard]] TreeMeshLod Finish() {
                std::vector<float> barkDeaths;
                std::vector<float> cardDeaths;
                const std::vector<std::uint32_t> barkDying = SortByDeath(m_barkDying, m_barkDyingDeaths, barkDeaths);
                const std::vector<std::uint32_t> cardDying = SortByDeath(m_cardDying, m_cardDyingDeaths, cardDeaths);
                m_mesh.m_indices.clear();
                m_mesh.m_indices.reserve(m_barkAlive.size() + barkDying.size() + m_cardAlive.size() + cardDying.size());
                const std::array<const std::vector<std::uint32_t>*, 4> parts{ &m_barkAlive, &barkDying, &m_cardAlive, &cardDying };
                for (const std::vector<std::uint32_t>* part : parts) {
                    m_mesh.m_indices.insert(m_mesh.m_indices.end(), part->begin(), part->end());
                }
                m_mesh.m_barkIndexCount = static_cast<std::uint32_t>(m_barkAlive.size() + barkDying.size());
                m_mesh.m_cardIndexCount = static_cast<std::uint32_t>(m_cardAlive.size() + cardDying.size());
                m_mesh.m_barkAliveIndexCount = static_cast<std::uint32_t>(m_barkAlive.size());
                m_mesh.m_cardAliveIndexCount = static_cast<std::uint32_t>(m_cardAlive.size());
                m_mesh.m_barkDeaths = std::move(barkDeaths);
                m_mesh.m_cardDeaths = std::move(cardDeaths);
                return std::move(m_mesh);
            }

        private:
            /// @brief 枯れる三角形を、枯れる年齢の遅い順（同じなら足した順）に並べる。
            [[nodiscard]] static std::vector<std::uint32_t> SortByDeath(const std::vector<std::uint32_t>& triangles, const std::vector<double>& deaths, std::vector<float>& outDeaths) {
                std::vector<std::size_t> order(deaths.size());
                std::iota(order.begin(), order.end(), std::size_t{ 0 });
                std::stable_sort(order.begin(), order.end(), [&deaths](std::size_t lhs, std::size_t rhs) { return deaths[lhs] > deaths[rhs]; });
                std::vector<std::uint32_t> sorted;
                sorted.reserve(triangles.size());
                outDeaths.clear();
                outDeaths.reserve(order.size());
                for (const std::size_t t : order) {
                    sorted.insert(sorted.end(), { triangles[t * 3], triangles[t * 3 + 1], triangles[t * 3 + 2] });
                    outDeaths.push_back(static_cast<float>(deaths[t]));
                }
                return sorted;
            }

            TreeMeshLod m_mesh;
            std::vector<std::uint32_t> m_barkAlive;
            std::vector<std::uint32_t> m_barkDying;
            std::vector<double> m_barkDyingDeaths;
            std::vector<std::uint32_t> m_cardAlive;
            std::vector<std::uint32_t> m_cardDying;
            std::vector<double> m_cardDyingDeaths;
        };

        /// @brief 頂点を作る（試作の vert の 26 個の並び）。
        [[nodiscard]] TreeVertex MakeVertex(const TreeVec& center, const TreeVec& offset, const TreeVec& normal, const TreeVec& anchor, double t0, double t1, double death,
            double tipFraction, double branchWeight, double phase, double leafWeight, double trunkWeight, TreeVertexKind kind, double random, double shade,
            double colorValue, double u, double v) {
            TreeVertex vertex;
            vertex.m_center = center.ToFloat();
            vertex.m_offset = offset.ToFloat();
            vertex.m_normal = normal.ToFloat();
            vertex.m_anchor = anchor.ToFloat();
            vertex.m_growStart = static_cast<float>(t0);
            vertex.m_growEnd = static_cast<float>(t1);
            vertex.m_death = static_cast<float>(death);
            vertex.m_tipFraction = static_cast<float>(tipFraction);
            vertex.m_branchWeight = static_cast<float>(branchWeight);
            vertex.m_phase = static_cast<float>(phase);
            vertex.m_leafWeight = static_cast<float>(leafWeight);
            vertex.m_trunkWeight = static_cast<float>(trunkWeight);
            vertex.m_kind = static_cast<float>(static_cast<std::uint8_t>(kind));
            vertex.m_random = static_cast<float>(random);
            vertex.m_shade = static_cast<float>(shade);
            vertex.m_colorValue = static_cast<float>(colorValue);
            vertex.m_texCoord = Vector2(static_cast<float>(u), static_cast<float>(v));
            return vertex;
        }

        /// @brief 根元の広がりの倍率（幹だけ。地面で 1 + 広がり、高さ「広がりの高さ」で e^−3 まで減る）。
        [[nodiscard]] double FlareFactor(const TreeType& type, std::int32_t order, double y) {
            if (order != 0 || type.Get(TreeParam::TrunkFlare) <= 0.0) {
                return 1.0;
            }
            return 1.0 + type.Get(TreeParam::TrunkFlare) * std::exp(-3.0 * std::max(0.0, y) / type.Get(TreeParam::TrunkFlareHeight));
        }

        /// @brief 鎖 1 本を筒にする（試作の emitTube）。輪は鎖の付け根（分かれ目。親の芯の上なので、親の筒の中へ差し込まれる）と、鎖の節ごと。
        void EmitTube(TreeMeshAccumulator& builder, const TreeChain& chain, int sides, const TreeBuildState& state, bool shouldCloseTips) {
            const TreeSkeleton& skeleton = state.m_skeleton;
            const TreeType& type = state.m_type;
            const double height = state.m_context.m_height;
            const std::vector<std::int32_t>& nodes = chain.m_nodes;
            const std::size_t ringCount = nodes.size() + 1;
            std::vector<std::int32_t> points;
            points.reserve(ringCount);
            points.push_back(chain.m_start);
            points.insert(points.end(), nodes.begin(), nodes.end());
            std::vector<TreeVec> tangents(ringCount);
            for (std::size_t k = 0; k < ringCount; ++k) {
                const TreeVec here = skeleton.GetPosition(points[k]);
                TreeVec sum;
                if (k + 1 < ringCount) {
                    sum = sum + TreeNormalize(skeleton.GetPosition(points[k + 1]) - here);
                }
                if (k > 0) {
                    sum = sum + TreeNormalize(here - skeleton.GetPosition(points[k - 1]));
                }
                tangents[k] = TreeNormalize(sum);
            }
            // 輪の向き: 最初の輪で決め、後は前の輪の向きを今の接線に垂直へ写す（ねじれない）
            TreeVec ringNormal = std::fabs(tangents[0].y) < 0.9 ? tangents[0].Cross(TreeVec{ 0.0, 1.0, 0.0 }) : tangents[0].Cross(TreeVec{ 1.0, 0.0, 0.0 });
            ringNormal = TreeNormalize(ringNormal);
            const double tipRadius = state.m_tipRadius;
            const double firstRadius = std::max(0.004, state.m_radius[static_cast<std::size_t>(nodes.front())]);
            const double vScale = 1.0 / (kTreeTau * firstRadius);
            const double chainRandom = TreeFract(chain.m_phase * 7.31 + chain.m_id * 0.6180339);
            std::vector<std::uint32_t> ringBase;
            ringBase.reserve(ringCount);
            double along = 0.0;
            TreeMeshLod& mesh = builder.GetMesh();
            for (std::size_t k = 0; k < ringCount; ++k) {
                const std::int32_t i = points[k];
                const std::int32_t v = k == 0 ? nodes.front() : i;
                const auto vi = static_cast<std::size_t>(v);
                if (k > 0) {
                    along += state.m_structure.m_segment[static_cast<std::size_t>(i)];
                    const TreeVec& t = tangents[k];
                    const double d = ringNormal.Dot(t);
                    ringNormal = TreeNormalize(ringNormal - t * d);
                }
                const TreeVec& tangent = tangents[k];
                const TreeVec binormal = tangent.Cross(ringNormal);
                const TreeVec center = skeleton.GetPosition(i);
                const TreeVec anchor = k > 0 ? skeleton.GetPosition(skeleton.m_parent[i]) : center;
                const double fullRadius = state.m_radius[vi];
                const double flare = FlareFactor(type, chain.m_order, center.y);
                const double radius = fullRadius * flare;
                const double tipFraction = std::min(1.0, tipRadius / fullRadius);
                const double branchWeight = (k == 0 && chain.m_order > 0) ? state.m_wind.m_branchWeight[static_cast<std::size_t>(chain.m_start)] : state.m_wind.m_branchWeight[vi];
                const double phase = state.m_wind.m_phase[vi];
                const double relativeHeight = std::max(0.0, center.y) / height;
                const double trunkWeight = relativeHeight * relativeHeight;
                const double shade = state.m_context.ShadeAt(center.x, center.y, center.z);
                const double colorValue = TreeClamp01(center.y / height);
                const double texV = along * vScale; // 長さの向きの UV（太さに応じて横の繰り返しを変え、伸びて見えないようにする）
                ringBase.push_back(builder.GetVertexCount());
                if (!mesh.m_nodeRingFirstVertex.empty()) {
                    if (k == 0) {
                        mesh.m_chainRingFirstVertex[static_cast<std::size_t>(chain.m_id)] = static_cast<std::int32_t>(builder.GetVertexCount());
                    }
                    else {
                        mesh.m_nodeRingFirstVertex[static_cast<std::size_t>(i)] = static_cast<std::int32_t>(builder.GetVertexCount());
                        mesh.m_nodeFlare[static_cast<std::size_t>(i)] = static_cast<float>(flare);
                    }
                }
                for (int j = 0; j <= sides; ++j) {
                    const double theta = static_cast<double>(j % sides) / sides * kTreeTau;
                    const double ct = std::cos(theta);
                    const double st = std::sin(theta);
                    const TreeVec radial = ringNormal * ct + binormal * st;
                    builder.AddVertex(MakeVertex(center, radial * radius, radial, anchor, state.m_timeline.m_start[vi], state.m_timeline.m_end[vi], state.m_timeline.m_death[vi],
                        tipFraction, branchWeight, phase, 0.0, trunkWeight, TreeVertexKind::Bark, chainRandom, shade, colorValue, static_cast<double>(j) / sides, texV));
                }
            }
            const double dieAt = chain.m_isJuvenile ? state.m_timeline.m_death[static_cast<std::size_t>(nodes.front())] : kTreeNever; // 若木の下枝の鎖は、年齢 1 より前に枯れる
            const auto sideCount = static_cast<std::uint32_t>(sides);
            for (std::size_t k = 1; k < ringCount; ++k) {
                const std::uint32_t a0 = ringBase[k - 1];
                const std::uint32_t b0 = ringBase[k];
                for (std::uint32_t j = 0; j < sideCount; ++j) {
                    const std::uint32_t a = a0 + j;
                    const std::uint32_t b = a0 + j + 1;
                    const std::uint32_t c = b0 + j;
                    const std::uint32_t d = b0 + j + 1;
                    builder.AddTriangle(a, b, c, false, dieAt);
                    builder.AddTriangle(b, d, c, false, dieAt);
                }
            }
            // 先を閉じる（太い先と折れた先だけ）
            const std::int32_t last = nodes.back();
            const auto lastIndex = static_cast<std::size_t>(last);
            if (!shouldCloseTips || !state.m_children[lastIndex].empty()) {
                return;
            }
            const bool isBroken = skeleton.HasFlag(last, TreeNodeFlag::Broken);
            const double fullRadius = state.m_radius[lastIndex];
            if (!isBroken && fullRadius < 0.012) {
                return;
            }
            const TreeVec& tangent = tangents[ringCount - 1];
            const std::uint32_t base = ringBase[ringCount - 1];
            const TreeVec center = skeleton.GetPosition(last);
            const TreeVec parent = skeleton.GetPosition(skeleton.m_parent[last]);
            const double flare = FlareFactor(type, chain.m_order, center.y);
            const double radius = fullRadius * flare;
            const double tipFraction = std::min(1.0, tipRadius / fullRadius);
            const double t0 = state.m_timeline.m_start[lastIndex];
            const double t1 = state.m_timeline.m_end[lastIndex];
            const double death = state.m_timeline.m_death[lastIndex];
            const double branchWeight = state.m_wind.m_branchWeight[lastIndex];
            const double phase = state.m_wind.m_phase[lastIndex];
            const double relativeHeight = std::max(0.0, center.y) / height;
            const double trunkWeight = relativeHeight * relativeHeight;
            const double shade = state.m_context.ShadeAt(center.x, center.y, center.z);
            const double colorValue = TreeClamp01(center.y / height);
            if (!isBroken) {
                const std::uint32_t apex = builder.AddVertex(MakeVertex(center, tangent * (radius * 1.2), tangent, parent, t0, t1, death, tipFraction, branchWeight, phase, 0.0,
                    trunkWeight, TreeVertexKind::Bark, chainRandom, shade, colorValue, 0.5, 0.0));
                for (std::uint32_t j = 0; j < sideCount; ++j) {
                    builder.AddTriangle(base + j, base + j + 1, apex, false, dieAt);
                }
                return;
            }
            // 折れた先: ぎざぎざの輪と、少しくぼんだ真ん中
            const std::uint32_t jag = builder.GetVertexCount();
            for (std::uint32_t j = 0; j <= sideCount; ++j) {
                const TreeVertex ring = mesh.m_vertices[base + j]; // 最後の輪の頂点の写し（足す前に写す）
                const std::uint32_t hashInput = static_cast<std::uint32_t>(last) * 131u + (j % sideCount);
                const double heightJag = radius * (0.15 + 0.85 * TreeFract(ProceduralRandom::Hash(hashInput) / 4294967296.0 * 7.0));
                const TreeVec offset{ ring.m_offset.x * 0.9, ring.m_offset.y * 0.9, ring.m_offset.z * 0.9 };
                const TreeVec normal = TreeNormalize(ring.m_normal.x + tangent.x * 0.6, ring.m_normal.y + tangent.y * 0.6, ring.m_normal.z + tangent.z * 0.6);
                builder.AddVertex(MakeVertex(center + tangent * heightJag, offset, normal, parent + tangent * heightJag, t0, t1, death, tipFraction, branchWeight, phase, 0.0,
                    trunkWeight, TreeVertexKind::Bark, chainRandom, shade * 0.85, colorValue, static_cast<double>(j) / sides, 0.0));
            }
            const std::uint32_t middle = builder.AddVertex(MakeVertex(center + tangent * (radius * 0.1), TreeVec{}, tangent, parent, t0, t1, death, tipFraction, branchWeight,
                phase, 0.0, trunkWeight, TreeVertexKind::Bark, chainRandom, shade * 0.8, colorValue, 0.5, 0.0));
            for (std::uint32_t j = 0; j < sideCount; ++j) {
                builder.AddTriangle(base + j, base + j + 1, jag + j, false, dieAt);
                builder.AddTriangle(base + j + 1, jag + j + 1, jag + j, false, dieAt);
                builder.AddTriangle(jag + j, jag + j + 1, middle, false, dieAt);
            }
        }

        /// @brief 葉・花・葉の塊の板 1 枚（2 つの三角形。試作の emitCard）。節と一緒に育つ（縮む先 = 親の節 + 葉の、節からのずれ）。
        /// @param life 育ちの年齢を替えるとき（LOD2 の葉の塊）。そのときは縮む先を板の中心にする
        void EmitCard(TreeMeshAccumulator& builder, const TreeCard& card, const TreeBuildState& state, TreeVertexKind kind, double sizeMultiplier, const CardLife* life) {
            const TreeSkeleton& skeleton = state.m_skeleton;
            const auto v = static_cast<std::size_t>(card.m_node);
            const std::int32_t parent = skeleton.m_parent[card.m_node];
            const double halfWidth = card.m_width * 0.5 * sizeMultiplier;
            const double halfHeight = card.m_height * 0.5 * sizeMultiplier;
            const TreeVec anchor = life != nullptr ? card.m_center : skeleton.GetPosition(parent) + (card.m_center - skeleton.GetPosition(card.m_node));
            const CardLife cardLife = life != nullptr ? *life : CardLife{ state.m_timeline.m_start[v], state.m_timeline.m_end[v], card.m_death };
            const double branchWeight = state.m_wind.m_branchWeight[v];
            const double phase = state.m_wind.m_phase[v];
            const double relativeHeight = std::max(0.0, card.m_center.y) / state.m_context.m_height;
            const double trunkWeight = relativeHeight * relativeHeight;
            const double shade = state.m_context.ShadeAt(card.m_center.x, card.m_center.y, card.m_center.z);
            const std::uint32_t base = builder.GetVertexCount();
            for (int q = 0; q < 4; ++q) {
                const int i = (q == 1 || q == 2) ? 1 : 0;
                const int j = q >= 2 ? 1 : 0;
                const double su = i * 2.0 - 1.0;
                const double sv = j * 2.0 - 1.0;
                const TreeVec offset = card.m_right * (su * halfWidth) + card.m_up * (sv * halfHeight);
                builder.AddVertex(MakeVertex(card.m_center, offset, card.m_normal, anchor, cardLife.m_start, cardLife.m_end, cardLife.m_death, 1.0, branchWeight, phase,
                    j == 1 ? 1.0 : 0.35, trunkWeight, kind, card.m_random, shade, card.m_colorValue, i, j));
            }
            builder.AddTriangle(base, base + 1, base + 2, true, cardLife.m_death);
            builder.AddTriangle(base, base + 2, base + 3, true, cardLife.m_death);
            if (kind == TreeVertexKind::Flower) {
                builder.CountFlowerTriangles(2);
            }
            else {
                builder.CountLeafTriangles(2);
            }
        }

        /// @brief LOD2 の葉の塊の 1 枚（板と、まとめた育ちの年齢）。
        struct ClumpCard {
            TreeCard m_card;
            CardLife m_life;
        };

        /// @brief LOD2 の葉の塊: 升（と枯れる年齢の帯）ごとに、葉を 1 枚の大きな板にまとめる（試作の clumpLeaves）。塊は最初の葉が入った順。
        [[nodiscard]] std::vector<ClumpCard> ClumpLeaves(const TreeBuildState& state, double cell) {
            struct Group {
                int m_count = 0;
                TreeVec m_sum;
                double m_start = 9.0;
                double m_end = 9.0;
                double m_death = 0.0;
                std::int32_t m_node = 0;
                double m_random = 0.0;
                double m_colorValue = 0.0;
                double m_size = 0.0;
            };
            std::map<std::tuple<std::int64_t, std::int64_t, std::int64_t, std::int64_t>, std::size_t> lookup;
            std::vector<Group> groups;
            for (const TreeCard& leaf : state.m_leaves) {
                const std::int64_t deathBand = leaf.m_death >= kTreeNever ? 999 : static_cast<std::int64_t>(std::round(leaf.m_death * 10.0));
                const auto key = std::make_tuple(static_cast<std::int64_t>(std::floor(leaf.m_center.x / cell)), static_cast<std::int64_t>(std::floor(leaf.m_center.y / cell)),
                    static_cast<std::int64_t>(std::floor(leaf.m_center.z / cell)), deathBand);
                auto [found, isInserted] = lookup.try_emplace(key, groups.size());
                if (isInserted) {
                    Group group;
                    group.m_node = leaf.m_node;
                    group.m_random = leaf.m_random;
                    groups.push_back(group);
                }
                Group& group = groups[found->second];
                const auto v = static_cast<std::size_t>(leaf.m_node);
                ++group.m_count;
                group.m_sum = group.m_sum + leaf.m_center;
                group.m_colorValue += leaf.m_colorValue;
                group.m_size += leaf.m_height;
                group.m_start = std::min(group.m_start, state.m_timeline.m_start[v]);
                group.m_end = std::min(group.m_end, state.m_timeline.m_end[v]);
                group.m_death = std::max(group.m_death, leaf.m_death);
            }
            std::vector<ClumpCard> clumps;
            clumps.reserve(groups.size());
            const double leafSize = state.m_type.Get(TreeParam::LeafSize);
            const TreeContext& context = state.m_context;
            const double midY = (context.m_crownBase + context.m_height) * 0.5;
            for (std::size_t index = 0; index < groups.size(); ++index) {
                const Group& group = groups[index];
                const TreeVec center = group.m_sum * (1.0 / group.m_count);
                const std::array<double, 2> axis = context.Axis(std::min(center.y, context.m_height));
                // 外向き + 少し上向き + 塊ごとのゆらぎ（同じ向きの板が並んで、つるりと見えるのを防ぐ）
                const std::uint32_t hash = ProceduralRandom::Hash(state.m_seed ^ (static_cast<std::uint32_t>(index + 1) * 0x9E3779B9u));
                const double turn = static_cast<double>(hash & 1023u) / 1024.0 * kTreeTau;
                const double tilt = static_cast<double>((hash >> 10u) & 1023u) / 1024.0;
                const double ox = center.x - axis[0];
                const double oz = center.z - axis[1];
                const double outwardLength = std::max(1e-6, std::hypot(ox, oz));
                const TreeVec normal = TreeNormalize(ox / outwardLength + std::cos(turn) * 0.45 * tilt,
                    (center.y - midY) / std::max(1.0, context.m_crownRadius) * 0.5 + 0.35 + std::sin(turn) * 0.45 * tilt, oz / outwardLength + std::sin(turn) * 0.3);
                TreeVec up = TreeNormalize(-normal.y * normal.x, 1.0 - normal.y * normal.y, -normal.y * normal.z);
                if (std::fabs(normal.y) > 0.98) {
                    up = TreeVec{ 1.0, 0.0, 0.0 };
                }
                const TreeVec right = TreeNormalize(up.Cross(normal));
                const double size = TreeClamp(std::sqrt(static_cast<double>(group.m_count)) * (group.m_size / group.m_count) * 0.75, leafSize, cell * 1.3);
                ClumpCard clump;
                clump.m_card.m_node = group.m_node;
                clump.m_card.m_center = center;
                clump.m_card.m_normal = normal;
                clump.m_card.m_up = up;
                clump.m_card.m_right = right;
                clump.m_card.m_width = size;
                clump.m_card.m_height = size;
                clump.m_card.m_random = group.m_random;
                clump.m_card.m_random2 = 0.0;
                clump.m_card.m_colorValue = group.m_colorValue / group.m_count;
                clump.m_card.m_death = group.m_death;
                clump.m_life = CardLife{ group.m_start, group.m_end, group.m_death };
                clumps.push_back(clump);
            }
            return clumps;
        }
    } // namespace

    TreeMeshLod BuildTreeMeshLod(const TreeBuildState& state, std::uint32_t lod) {
        const TreeType& type = state.m_type;
        TreeMeshAccumulator builder(static_cast<std::size_t>(state.m_skeleton.GetCount()), state.m_structure.m_chains.size(), lod == 0);
        const double trunkRadius = type.Get(TreeParam::TrunkRadius);
        const double cut = lod == 0 ? 0.0 : (lod == 1 ? type.Get(TreeParam::LodCut1) : type.Get(TreeParam::LodCut2)) * trunkRadius;
        const double maxSides = std::round(type.Get(TreeParam::ThickMaxSides));
        const double minSides = std::round(type.Get(TreeParam::ThickMinSides));
        for (const TreeChain& chain : state.m_structure.m_chains) {
            const double firstRadius = state.m_radius[static_cast<std::size_t>(chain.m_nodes.front())];
            if (chain.m_order > 0 && firstRadius < cut) {
                continue;
            }
            const int fullSides = static_cast<int>(TreeClamp(std::round(minSides + (maxSides - minSides) * std::sqrt(TreeClamp01(firstRadius / trunkRadius))), 3.0, 32.0));
            int sides = fullSides;
            if (lod == 1) {
                sides = std::max(3, static_cast<int>(std::round(fullSides * type.Get(TreeParam::LodSides1))));
            }
            else if (lod == 2) {
                sides = chain.m_order == 0 ? std::max(4, static_cast<int>(std::round(fullSides * 0.35))) : 3;
            }
            EmitTube(builder, chain, sides, state, lod < 2);
        }
        if (lod == 0) {
            for (const TreeCard& leaf : state.m_leaves) {
                EmitCard(builder, leaf, state, TreeVertexKind::Leaf, 1.0, nullptr);
            }
            for (const TreeCard& flower : state.m_flowers) {
                EmitCard(builder, flower, state, TreeVertexKind::Flower, 1.0, nullptr);
            }
        }
        else if (lod == 1) {
            const double keep = type.Get(TreeParam::LodLeafKeep1);
            const double multiplier = 1.0 / std::sqrt(keep);
            for (const TreeCard& leaf : state.m_leaves) {
                if (leaf.m_random2 < keep) {
                    EmitCard(builder, leaf, state, TreeVertexKind::Leaf, multiplier, nullptr);
                }
            }
            for (const TreeCard& flower : state.m_flowers) {
                if (flower.m_random2 < keep) {
                    EmitCard(builder, flower, state, TreeVertexKind::Flower, multiplier, nullptr);
                }
            }
        }
        else {
            for (const ClumpCard& clump : ClumpLeaves(state, type.Get(TreeParam::LodClump))) {
                EmitCard(builder, clump.m_card, state, TreeVertexKind::Clump, 1.0, &clump.m_life);
            }
            for (const TreeCard& flower : state.m_flowers) {
                if (flower.m_random2 < 0.3) {
                    EmitCard(builder, flower, state, TreeVertexKind::Flower, 1.8, nullptr);
                }
            }
        }
        return builder.Finish();
    }
} // namespace Engine
