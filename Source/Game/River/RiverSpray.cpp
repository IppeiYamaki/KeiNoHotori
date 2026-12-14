#include "Game/River/RiverSpray.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <utility>

#include "Engine/Graphics/Terrain/TerrainHeightField.h"
#include "Game/River/RiverShallowWater.h"

namespace {
    /// @brief 幕の範囲の線を外す時に、当たる線の範囲の外へ広げる距離（m）。
    constexpr float kCurtainMargin = 0.5f;

    /// @brief 境 1 つの、低い枡の真ん中と、線の向きの軸（0 = 線が x の向き、1 = z の向き）。
    struct EdgeInfo final {
        RiverSpray::SprayEdge m_edge;
        float m_x = 0.0f;
        float m_z = 0.0f;
        float m_lowLevel = 0.0f;
        int m_axis = 0;
    };

    /// @brief つなぐ相手を探す、小さな union-find。
    class Groups final {
    public:
        explicit Groups(std::size_t count) : m_parent(count) { std::iota(m_parent.begin(), m_parent.end(), std::size_t{ 0 }); }
        [[nodiscard]] std::size_t Find(std::size_t i) {
            while (m_parent[i] != i) {
                m_parent[i] = m_parent[m_parent[i]];
                i = m_parent[i];
            }
            return i;
        }
        void Join(std::size_t a, std::size_t b) { m_parent[Find(a)] = Find(b); }

    private:
        std::vector<std::size_t> m_parent;
    };

    [[nodiscard]] float Distance(const EdgeInfo& a, const EdgeInfo& b) { return std::hypot(a.m_x - b.m_x, a.m_z - b.m_z); }

    /// @brief 2 つの集まりの、一番近い境どうしの距離。
    [[nodiscard]] float GroupGap(const std::vector<std::size_t>& a, const std::vector<std::size_t>& b, const std::vector<EdgeInfo>& edges) {
        float best = 1.0e9f;
        for (const std::size_t i : a) {
            for (const std::size_t j : b) {
                best = std::min(best, Distance(edges[i], edges[j]));
            }
        }
        return best;
    }

    /// @brief 集まりの、線の向きの軸（多い方）と、その軸の上の範囲。
    struct GroupSpan final {
        int m_axis = 0;
        float m_low = 0.0f;
        float m_high = 0.0f;
    };

    [[nodiscard]] GroupSpan ComputeSpan(const std::vector<std::size_t>& group, const std::vector<EdgeInfo>& edges) {
        std::size_t alongX = 0;
        for (const std::size_t i : group) {
            alongX += edges[i].m_axis == 0 ? 1 : 0;
        }
        GroupSpan span;
        span.m_axis = alongX * 2 >= group.size() ? 0 : 1;
        span.m_low = 1.0e9f;
        span.m_high = -1.0e9f;
        for (const std::size_t i : group) {
            const float s = span.m_axis == 0 ? edges[i].m_x : edges[i].m_z;
            span.m_low = std::min(span.m_low, s);
            span.m_high = std::max(span.m_high, s);
        }
        return span;
    }

    /// @brief 枡の水面（川床 + 深さ）。
    [[nodiscard]] float LevelAt(const RiverShallowWater& water, std::size_t i) { return water.GetBed()[i] + water.GetDepth()[i]; }
} // namespace

namespace RiverSpray {
    SprayLayout ComputeLayout(const RiverShallowWater& water, const Engine::TerrainHeightField* field, const std::vector<CurtainRegion>& curtains) {
        SprayLayout layout;
        const std::uint32_t cellsX = water.GetCellsX();
        const std::uint32_t cellsZ = water.GetCellsZ();
        const float size = water.GetCellSize();
        const std::vector<float>& depth = water.GetDepth();
        // ① 当たる線の境: 水のある隣どうし（4 方向）で、水面が kMinStep 以上下がる所。低い枡が水の当たる側
        std::vector<EdgeInfo> edges;
        for (std::uint32_t z = 0; z < cellsZ; ++z) {
            for (std::uint32_t x = 0; x < cellsX; ++x) {
                const std::size_t i = static_cast<std::size_t>(z) * cellsX + x;
                if (depth[i] <= RiverShallowWater::kDryDepth) {
                    continue;
                }
                constexpr int kAround[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                for (const auto& around : kAround) {
                    const int nx = static_cast<int>(x) + around[0];
                    const int nz = static_cast<int>(z) + around[1];
                    if (nx < 0 || nz < 0 || nx >= static_cast<int>(cellsX) || nz >= static_cast<int>(cellsZ)) {
                        continue;
                    }
                    const std::size_t n = static_cast<std::size_t>(nz) * cellsX + static_cast<std::size_t>(nx);
                    if (depth[n] <= RiverShallowWater::kDryDepth || LevelAt(water, i) - LevelAt(water, n) < kMinStep || (depth[i] < kWetDepth && depth[n] < kWetDepth)) {
                        continue;
                    }
                    EdgeInfo info;
                    info.m_edge = { i, n, around[0], around[1] };
                    info.m_x = water.GetOriginX() + static_cast<float>(nx) * size;
                    info.m_z = water.GetOriginZ() + static_cast<float>(nz) * size;
                    info.m_lowLevel = LevelAt(water, n);
                    info.m_axis = around[1] != 0 ? 0 : 1; // 南北に下がる境は、線が東西（x）の向き
                    edges.push_back(info);
                }
            }
        }
        layout.m_edgeCount = edges.size();
        // ② 幕が滝つぼまで届く範囲: その当たる線を足し、範囲の下の境を外す
        std::vector<std::uint8_t> isCurtain(edges.size(), 0);
        for (const CurtainRegion& region : curtains) {
            layout.m_curtains.push_back(region.m_spray);
            for (std::size_t k = 0; k < edges.size(); ++k) {
                const Engine::Vector3 offset(edges[k].m_x - region.m_lipCenter.x, 0.0f, edges[k].m_z - region.m_lipCenter.z);
                const float across = offset.Dot(region.m_across);
                const float forward = offset.Dot(region.m_forward);
                if (across >= region.m_low - kCurtainMargin && across <= region.m_high + kCurtainMargin && forward >= -kCurtainMargin &&
                    forward <= region.m_impactForward + 2.0f * kCurtainMargin) {
                    isCurtain[k] = 1;
                }
            }
        }
        std::vector<EdgeInfo> kept;
        for (std::size_t k = 0; k < edges.size(); ++k) {
            if (isCurtain[k] != 0) {
                ++layout.m_curtainEdgeCount;
            }
            else {
                kept.push_back(edges[k]);
            }
        }
        // ③ 同じ段の切れ端をつなぐ（境の真ん中が kJoinGap 以内で、低い側の水面の差が kSameStep 以内）
        Groups steps(kept.size());
        for (std::size_t a = 0; a < kept.size(); ++a) {
            for (std::size_t b = a + 1; b < kept.size(); ++b) {
                if (Distance(kept[a], kept[b]) <= kJoinGap && std::abs(kept[a].m_lowLevel - kept[b].m_lowLevel) <= kSameStep) {
                    steps.Join(a, b);
                }
            }
        }
        std::vector<std::vector<std::size_t>> stepGroups;
        {
            std::vector<int> index(kept.size(), -1);
            for (std::size_t k = 0; k < kept.size(); ++k) {
                const std::size_t root = steps.Find(k);
                if (index[root] < 0) {
                    index[root] = static_cast<int>(stepGroups.size());
                    stepGroups.emplace_back();
                }
                stepGroups[static_cast<std::size_t>(index[root])].push_back(k);
            }
        }
        // ④ 縦に続く列を帯にまとめる（一番近い境が kBandGap 以内で、線の向きが同じで、その向きの範囲が重なる）
        std::vector<GroupSpan> spans;
        for (const std::vector<std::size_t>& group : stepGroups) {
            spans.push_back(ComputeSpan(group, kept));
        }
        Groups bands(stepGroups.size());
        for (std::size_t a = 0; a < stepGroups.size(); ++a) {
            for (std::size_t b = a + 1; b < stepGroups.size(); ++b) {
                const bool isOverlap = spans[a].m_axis == spans[b].m_axis && std::min(spans[a].m_high, spans[b].m_high) >= std::max(spans[a].m_low, spans[b].m_low) - size;
                if (isOverlap && GroupGap(stepGroups[a], stepGroups[b], kept) <= kBandGap) {
                    bands.Join(a, b);
                }
            }
        }
        std::vector<std::vector<std::size_t>> bandGroups;
        {
            std::vector<int> index(stepGroups.size(), -1);
            for (std::size_t g = 0; g < stepGroups.size(); ++g) {
                const std::size_t root = bands.Find(g);
                if (index[root] < 0) {
                    index[root] = static_cast<int>(bandGroups.size());
                    bandGroups.emplace_back();
                }
                std::vector<std::size_t>& band = bandGroups[static_cast<std::size_t>(index[root])];
                band.insert(band.end(), stepGroups[g].begin(), stepGroups[g].end());
            }
        }
        layout.m_bandCount = bandGroups.size();
        // ⑤ 帯を、線の向きに kSegmentLength までに分ける
        for (const std::vector<std::size_t>& band : bandGroups) {
            const GroupSpan span = ComputeSpan(band, kept);
            const int pieces = std::max(1, static_cast<int>(std::ceil((span.m_high - span.m_low + size) / kSegmentLength)));
            const float step = (span.m_high - span.m_low + size) / static_cast<float>(pieces);
            for (int p = 0; p < pieces; ++p) {
                const float from = span.m_low - size * 0.5f + step * static_cast<float>(p);
                SpraySegment segment;
                float sumX = 0.0f;
                float sumZ = 0.0f;
                float sumLevel = 0.0f;
                Engine::Vector3 down(0.0f, 0.0f, 0.0f);
                for (const std::size_t k : band) {
                    const float s = span.m_axis == 0 ? kept[k].m_x : kept[k].m_z;
                    if (s < from || s >= from + step + (p == pieces - 1 ? 1.0e-3f : 0.0f)) {
                        continue;
                    }
                    segment.m_edges.push_back(kept[k].m_edge);
                    sumX += kept[k].m_x;
                    sumZ += kept[k].m_z;
                    sumLevel += kept[k].m_lowLevel;
                    down += Engine::Vector3(static_cast<float>(kept[k].m_edge.m_dx), 0.0f, static_cast<float>(kept[k].m_edge.m_dz));
                }
                if (segment.m_edges.empty()) {
                    continue;
                }
                const float count = static_cast<float>(segment.m_edges.size());
                segment.m_center = Engine::Vector3(sumX / count, sumLevel / count, sumZ / count);
                const Engine::Vector3 axis = span.m_axis == 0 ? Engine::Vector3(1.0f, 0.0f, 0.0f) : Engine::Vector3(0.0f, 0.0f, 1.0f);
                segment.m_halfLine = axis * (step * 0.5f);
                segment.m_downstream = down.LengthSquared() > 0.0f ? down.Normalized() : Engine::Vector3(0.0f, 0.0f, -1.0f);
                if (field != nullptr) {
                    if (const std::optional<float> ground = field->TryGetHeight(segment.m_center.x, segment.m_center.z); ground.has_value() && *ground > segment.m_center.y) {
                        segment.m_center.y = *ground + kLiftAboveGround;
                        segment.m_isLifted = true;
                        ++layout.m_liftedCount;
                    }
                }
                layout.m_segments.push_back(std::move(segment));
            }
        }
        return layout;
    }

    SprayAmount Measure(const SpraySegment& segment, const RiverShallowWater& water) {
        SprayAmount amount;
        if (segment.m_edges.empty()) {
            return amount;
        }
        const std::vector<float>& depth = water.GetDepth();
        const std::vector<float>& hu = water.GetMomentumX();
        const std::vector<float>& hv = water.GetMomentumZ();
        float drop = 0.0f;
        float flow = 0.0f;
        for (const SprayEdge& edge : segment.m_edges) {
            if (edge.m_high >= depth.size() || edge.m_low >= depth.size()) {
                continue;
            }
            drop += LevelAt(water, edge.m_high) - LevelAt(water, edge.m_low);
            const float across = std::max({ hu[edge.m_high] * static_cast<float>(edge.m_dx) + hv[edge.m_high] * static_cast<float>(edge.m_dz),
                hu[edge.m_low] * static_cast<float>(edge.m_dx) + hv[edge.m_low] * static_cast<float>(edge.m_dz), 0.0f });
            flow += across;
            amount.m_isDry = amount.m_isDry && depth[edge.m_low] < kWetDepth;
        }
        const float count = static_cast<float>(segment.m_edges.size());
        amount.m_drop = std::max(drop / count, 0.0f);
        amount.m_flow = flow / count;
        return amount;
    }

    float ComputeIntensity(const SprayAmount& amount) {
        if (amount.m_isDry || !std::isfinite(amount.m_flow)) {
            return 0.0f;
        }
        return std::clamp(amount.m_flow / kFullFlow, 0.0f, 1.0f);
    }

    float ComputeSourceHeight(const RiverShallowWater& water, const Engine::TerrainHeightField* field, float x, float z, float fallback) {
        constexpr float kSearchRadius = 1.0f; // 乾いた枡の時に、水のある枡を探す距離（m）
        const float size = water.GetCellSize();
        const std::vector<float>& depth = water.GetDepth();
        const std::vector<float>& bed = water.GetBed();
        float height = fallback;
        if (size > 0.0f && water.GetCellsX() > 0 && water.GetCellsZ() > 0) {
            const int centerX = static_cast<int>(std::lround((x - water.GetOriginX()) / size));
            const int centerZ = static_cast<int>(std::lround((z - water.GetOriginZ()) / size));
            const int reach = static_cast<int>(std::ceil(kSearchRadius / size));
            float best = kSearchRadius + 1.0e-3f;
            for (int dz = -reach; dz <= reach; ++dz) {
                for (int dx = -reach; dx <= reach; ++dx) {
                    const int cellX = centerX + dx;
                    const int cellZ = centerZ + dz;
                    if (cellX < 0 || cellZ < 0 || cellX >= static_cast<int>(water.GetCellsX()) || cellZ >= static_cast<int>(water.GetCellsZ())) {
                        continue;
                    }
                    const std::size_t i = static_cast<std::size_t>(cellZ) * water.GetCellsX() + static_cast<std::size_t>(cellX);
                    const float distance = std::hypot(water.GetOriginX() + static_cast<float>(cellX) * size - x, water.GetOriginZ() + static_cast<float>(cellZ) * size - z);
                    if (depth[i] > RiverShallowWater::kDryDepth && distance < best) {
                        best = distance;
                        height = bed[i] + depth[i];
                    }
                }
            }
        }
        if (field != nullptr) {
            if (const std::optional<float> ground = field->TryGetHeight(x, z); ground.has_value() && *ground > height) {
                height = *ground + kLiftAboveGround;
            }
        }
        return height;
    }

    CurtainRegion MakeCurtainRegion(const CurtainShapeValues& shape, float low, float high, const RiverShallowWater& water, const Engine::TerrainHeightField* field) {
        CurtainRegion region;
        region.m_low = low * shape.m_impactHalfWidth;
        region.m_high = high * shape.m_impactHalfWidth;
        region.m_lipCenter = shape.m_lipCenter;
        region.m_across = shape.m_across;
        region.m_forward = shape.m_forward;
        region.m_impactForward = (shape.m_impact - shape.m_lipCenter).Dot(shape.m_forward);
        region.m_spray.m_center = shape.m_impact + shape.m_across * ((region.m_low + region.m_high) * 0.5f);
        // 出す高さは、谷のデータの滝つぼの水位ではなく、焼いた水の水面（段の線と同じ決め方。18 m の滝で水位が水面より 0.55 m 低かった）
        region.m_spray.m_center.y = ComputeSourceHeight(water, field, region.m_spray.m_center.x, region.m_spray.m_center.z, region.m_spray.m_center.y);
        region.m_spray.m_halfLine = shape.m_across * ((region.m_high - region.m_low) * 0.5f + kHalfDepth);
        region.m_spray.m_forward = shape.m_forward;
        region.m_spray.m_drop = shape.m_drop;
        region.m_spray.m_amount = shape.m_amount;
        return region;
    }

    Engine::WaterSpraySource MakeSource(const SpraySegment& segment, const Engine::FallSprayScale& scale, float intensity) {
        const float length = 2.0f * segment.m_halfLine.Length();
        Engine::WaterSpraySource source;
        source.m_position = segment.m_center;
        source.m_velocity = segment.m_downstream * kSideSpeed + Engine::Vector3::Up() * scale.m_upSpeed;
        source.m_spreadDegrees = kSpreadDegrees;
        source.m_dropletRate = kDropletPerMeter * length * scale.m_droplet;
        source.m_cloudRate = kCloudPerMeter * length * scale.m_cloud;
        source.m_foamRate = 0.0f;
        source.m_mistRate = kMistPerMeter * length * scale.m_mist;
        source.m_intensity = std::clamp(std::isfinite(intensity) ? intensity : 0.0f, 0.0f, 1.0f);
        source.m_halfLine = segment.m_halfLine;
        source.m_halfDepth = segment.m_downstream * kHalfDepth;
        return source;
    }

    float ComputeTallExtra(float drop) {
        if (!std::isfinite(drop)) {
            return 0.0f;
        }
        return std::clamp((drop - kTallDropStart) / kTallDropStep, 0.0f, kTallExtraMax);
    }

    Engine::WaterSpraySource MakeCurtainSource(const CurtainSpray& curtain, const Engine::FallSprayScale& scale) {
        const float length = 2.0f * curtain.m_halfLine.Length();
        const float extra = ComputeTallExtra(curtain.m_drop);
        Engine::WaterSpraySource source;
        source.m_position = curtain.m_center;
        source.m_velocity = curtain.m_forward * kSideSpeed + Engine::Vector3::Up() * scale.m_upSpeed;
        source.m_spreadDegrees = kSpreadDegrees;
        // しずくと霧の基本は、FW12 の Waterfall が幕の当たる所から出す（落差を見ない）。高い滝の分（E）だけ、ここで足す
        source.m_dropletRate = kDropletPerMeter * length * scale.m_droplet * extra;
        source.m_cloudRate = kCloudPerMeter * length * scale.m_cloud * std::sqrt(1.0f + extra);
        source.m_foamRate = 0.0f;
        source.m_mistRate = kMistPerMeter * length * scale.m_mist * extra;
        source.m_intensity = std::clamp(curtain.m_amount, 0.0f, 1.0f);
        source.m_halfLine = curtain.m_halfLine;
        source.m_halfDepth = curtain.m_forward * kHalfDepth;
        return source;
    }
} // namespace RiverSpray
