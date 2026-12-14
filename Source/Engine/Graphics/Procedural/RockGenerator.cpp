#include "Engine/Graphics/Procedural/RockGenerator.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <tuple>
#include <vector>

#include "Engine/Graphics/Procedural/ProceduralNoise.h"
#include "Engine/Graphics/Procedural/ProceduralRandom.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 岩の乱数の列の番号（木の列 1〜13、草の株の 13 と重ねない）。
        constexpr std::uint32_t kRockNoiseStream = 20;
        constexpr std::uint32_t kRockCutStream = 21;
        /// @brief 切り口の向きの y の範囲（真下は底の面に任せ、真上に近い向きも許す）。
        constexpr double kCutMinUp = -0.3;
        constexpr double kCutMaxUp = 0.9;
        /// @brief 同じ点とみなす距離の目盛り（半径 1 の球の上。分けた辺の点を、隣の面と共有するため）。
        constexpr double kWeldScale = 1.0e5;
        /// @brief 面積 0 とみなす外積の長さの 2 乗の上限。
        constexpr float kMinCrossSquared = 1.0e-14f;

        struct Plane final {
            Vector3 m_normal;
            float m_offset = 0.0f; ///< 原点からの距離（dot(p, m_normal) がこれより大きい点を面へ押し込む）
        };

        [[nodiscard]] bool IsFiniteIn(float value, float low, float high) { return std::isfinite(value) && value >= low && value <= high; }

        [[nodiscard]] bool IsValidDesc(const RockShapeDesc& desc) {
            const auto isSize = [](float value) { return std::isfinite(value) && value > 0.0f && value <= 100.0f; };
            return isSize(desc.m_size.x) && isSize(desc.m_size.y) && isSize(desc.m_size.z) && IsFiniteIn(desc.m_noiseAmount, 0.0f, 0.6f) &&
                std::isfinite(desc.m_noiseFrequency) && desc.m_noiseFrequency > 0.0f && desc.m_noiseFrequency <= 16.0f && desc.m_noiseOctaves >= 1 &&
                desc.m_noiseOctaves <= 6 && desc.m_cutCount <= 8 && IsFiniteIn(desc.m_cutDepth, 0.0f, 0.6f) && IsFiniteIn(desc.m_bottomFlatten, 0.0f, 0.9f) &&
                IsFiniteIn(desc.m_topFlatten, 0.0f, 0.9f);
        }

        /// @brief 正二十面体の 12 点（長さ 1）と 20 の面（外から見て時計回り = (b − a) × (c − a) が外向き）。
        void MakeIcosahedron(std::vector<Vector3>& points, std::vector<std::array<std::uint32_t, 3>>& faces) {
            const double t = (1.0 + std::sqrt(5.0)) * 0.5;
            const std::array<std::array<double, 3>, 12> raw{ { { -1, t, 0 }, { 1, t, 0 }, { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t }, { 0, 1, t }, { 0, -1, -t }, { 0, 1, -t },
                { t, 0, -1 }, { t, 0, 1 }, { -t, 0, -1 }, { -t, 0, 1 } } };
            for (const auto& p : raw) {
                points.push_back(Vector3(static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])).Normalized());
            }
            faces = { { { 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 }, { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 }, { 3, 9, 4 },
                { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 }, { 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 } } };
            // 向きは外積で決め直す（表を外向きにそろえる）
            for (auto& face : faces) {
                const Vector3& a = points[face[0]];
                const Vector3 cross = (points[face[1]] - a).Cross(points[face[2]] - a);
                if (cross.Dot(a + points[face[1]] + points[face[2]]) < 0.0f) {
                    std::swap(face[1], face[2]);
                }
            }
        }

        /// @brief 正二十面体の辺を subdivisions に分けた球（点は長さ 1。隣の面と点を共有する）。
        void MakeGeodesicSphere(std::uint32_t subdivisions, std::vector<Vector3>& directions, std::vector<std::uint32_t>& indices) {
            std::vector<Vector3> corners;
            std::vector<std::array<std::uint32_t, 3>> faces;
            MakeIcosahedron(corners, faces);
            std::map<std::tuple<std::int64_t, std::int64_t, std::int64_t>, std::uint32_t> welded;
            const auto addPoint = [&](const Vector3& point) {
                const Vector3 unit = point.Normalized();
                const auto key = std::make_tuple(std::llround(unit.x * kWeldScale), std::llround(unit.y * kWeldScale), std::llround(unit.z * kWeldScale));
                const auto [it, isNew] = welded.try_emplace(key, static_cast<std::uint32_t>(directions.size()));
                if (isNew) {
                    directions.push_back(unit);
                }
                return it->second;
            };
            const std::uint32_t n = subdivisions;
            std::vector<std::uint32_t> grid;
            for (const auto& face : faces) {
                const Vector3& a = corners[face[0]];
                const Vector3 ab = corners[face[1]] - a;
                const Vector3 ac = corners[face[2]] - a;
                // 面の中の点 (i, j)（i + j ≤ n）。a + ab × i/n + ac × j/n
                grid.assign(static_cast<std::size_t>(n + 1) * (n + 1), 0);
                for (std::uint32_t i = 0; i <= n; ++i) {
                    for (std::uint32_t j = 0; i + j <= n; ++j) {
                        const float u = static_cast<float>(i) / static_cast<float>(n);
                        const float v = static_cast<float>(j) / static_cast<float>(n);
                        grid[i * (n + 1) + j] = addPoint(a + ab * u + ac * v);
                    }
                }
                // (i, j) の空間で、元の面と同じ回り（どちらの三角形も (i, j) の空間で反時計回り = 元の a → b → c と同じ向き）
                for (std::uint32_t i = 0; i < n; ++i) {
                    for (std::uint32_t j = 0; i + j < n; ++j) {
                        indices.insert(indices.end(), { grid[i * (n + 1) + j], grid[(i + 1) * (n + 1) + j], grid[i * (n + 1) + j + 1] });
                        if (i + j + 1 < n) {
                            indices.insert(indices.end(), { grid[(i + 1) * (n + 1) + j], grid[(i + 1) * (n + 1) + j + 1], grid[i * (n + 1) + j + 1] });
                        }
                    }
                }
            }
        }

        /// @brief 種から切り口の面を作る（向きは y が kCutMinUp〜kCutMaxUp の一様な向き。距離は、凹凸の前の楕円体のその向きの広がり × (1 − 深さ)）。
        [[nodiscard]] std::vector<Plane> MakeCutPlanes(const RockShapeDesc& desc) {
            ProceduralRandom random(desc.m_seed, kRockCutStream);
            std::vector<Plane> planes;
            for (std::uint32_t cut = 0; cut < desc.m_cutCount; ++cut) {
                const double y = random.NextRange(kCutMinUp, kCutMaxUp);
                const double angle = random.NextUnit() * 2.0 * 3.14159265358979323846;
                const double ring = std::sqrt(std::max(0.0, 1.0 - y * y));
                const Vector3 normal(static_cast<float>(ring * std::cos(angle)), static_cast<float>(y), static_cast<float>(ring * std::sin(angle)));
                const double depth = desc.m_cutDepth * random.NextRange(0.5, 1.0);
                // 楕円体の、向き n の広がり（支持関数）は |半径 ⊙ n|
                const float extent = normal.Scale(desc.m_size).Length();
                planes.push_back({ normal, static_cast<float>(extent * (1.0 - depth)) });
            }
            if (desc.m_bottomFlatten > 0.0f) {
                planes.push_back({ Vector3(0.0f, -1.0f, 0.0f), desc.m_size.y * (1.0f - desc.m_bottomFlatten) });
            }
            if (desc.m_topFlatten > 0.0f) {
                planes.push_back({ Vector3(0.0f, 1.0f, 0.0f), desc.m_size.y * (1.0f - desc.m_topFlatten) });
            }
            return planes;
        }
    } // namespace

    std::optional<MeshGeometry> TryGenerateRockGeometry(const RockShapeDesc& desc, std::uint32_t lod) {
        if (!IsValidDesc(desc) || lod >= kRockLodCount) {
            ENGINE_LOG_ERROR(std::format("failed: rock description is out of range (size {} {} {}, noise {} frequency {} octaves {}, cuts {} depth {}, bottom flatten {}, top flatten {}, lod {}).",
                desc.m_size.x, desc.m_size.y, desc.m_size.z, desc.m_noiseAmount, desc.m_noiseFrequency, desc.m_noiseOctaves, desc.m_cutCount, desc.m_cutDepth,
                desc.m_bottomFlatten, desc.m_topFlatten, lod));
            return std::nullopt;
        }
        std::vector<Vector3> directions;
        std::vector<std::uint32_t> sphereIndices;
        MakeGeodesicSphere(kRockLodSubdivisions[lod], directions, sphereIndices);

        // 凹凸: 半径 1 の球の上の点 d で、1 + 強さ × ノイズ（種ごとにノイズの場所をずらす）
        ProceduralRandom noiseRandom(desc.m_seed, kRockNoiseStream);
        const std::uint32_t noiseSeed = noiseRandom.NextUint();
        const double offsetX = noiseRandom.NextRange(-100.0, 100.0);
        const double offsetY = noiseRandom.NextRange(-100.0, 100.0);
        const double offsetZ = noiseRandom.NextRange(-100.0, 100.0);
        const std::vector<Plane> planes = MakeCutPlanes(desc);
        std::vector<Vector3> positions;
        positions.reserve(directions.size());
        for (const Vector3& direction : directions) {
            const double noise = ProceduralNoise::SampleFractal(noiseSeed, direction.x * desc.m_noiseFrequency + offsetX, direction.y * desc.m_noiseFrequency + offsetY,
                direction.z * desc.m_noiseFrequency + offsetZ, desc.m_noiseOctaves);
            const auto radius = static_cast<float>(1.0 + desc.m_noiseAmount * noise);
            Vector3 position = (direction * radius).Scale(desc.m_size);
            // 切り口と底: 面より外の点を、面の法線の向きに面まで押し込む（面の上に平らな割れ面ができる）
            for (const Plane& plane : planes) {
                const float over = position.Dot(plane.m_normal) - plane.m_offset;
                if (over > 0.0f) {
                    position = position - plane.m_normal * over;
                }
            }
            positions.push_back(position);
        }

        // 面積 0 の三角形を落とし、法線は面の外積（面積の 2 倍の重み）の和
        MeshGeometry geometry;
        std::vector<Vector3> normals(positions.size(), Vector3::Zero());
        geometry.m_indices.reserve(sphereIndices.size());
        for (std::size_t t = 0; t + 2 < sphereIndices.size(); t += 3) {
            const std::uint32_t a = sphereIndices[t];
            const std::uint32_t b = sphereIndices[t + 1];
            const std::uint32_t c = sphereIndices[t + 2];
            const Vector3 cross = (positions[b] - positions[a]).Cross(positions[c] - positions[a]);
            if (cross.LengthSquared() <= kMinCrossSquared) {
                continue;
            }
            normals[a] = normals[a] + cross;
            normals[b] = normals[b] + cross;
            normals[c] = normals[c] + cross;
            geometry.m_indices.insert(geometry.m_indices.end(), { a, b, c });
        }
        const float uvScale = 0.5f / std::max({ desc.m_size.x, desc.m_size.y, desc.m_size.z });
        geometry.m_vertices.reserve(positions.size());
        for (std::size_t i = 0; i < positions.size(); ++i) {
            const Vector3 normal = normals[i].LengthSquared() > 0.0f ? normals[i].Normalized() : directions[i];
            geometry.m_vertices.push_back({ positions[i], normal, { 0.5f + positions[i].x * uvScale, 0.5f - positions[i].z * uvScale } });
        }
        return geometry;
    }
} // namespace Engine
