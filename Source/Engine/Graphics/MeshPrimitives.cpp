#include "Engine/Graphics/MeshPrimitives.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <numbers>
#include <span>
#include <utility>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 立方体と平面の 1 つの面（外から見たときの右と上の向き）。
        struct QuadFace {
            Vector3 m_normal;
            Vector3 m_right;
            Vector3 m_up;
        };

        /// @brief 立方体の 6 つの面。各面を外から見たとき、右と上がこの向きになる（左手系では時計回りが表）。
        ///        平面は、上の面（4 番目）と同じ向きにする。
        constexpr std::array<QuadFace, 6> kCubeFaces = { {
            { { 0.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } },
            { { 0.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } },
            { { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f } },
            { { -1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f, 0.0f } },
            { { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } },
            { { 0.0f, -1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f } },
        } };
        constexpr std::size_t kCubeTopFaceIndex = 4;

        /// @brief 回転体（Y 軸の周りの面）の 1 本の輪。横から見た輪郭の、上から下の順に並べる。
        struct LatheRing {
            float m_y = 0.0f;            ///< 輪の高さ
            float m_radius = 0.0f;       ///< 輪の半径（極では使わない）
            float m_normalRadial = 0.0f; ///< 法線の、Y 軸から離れる向きの成分（極では使わない）
            float m_normalY = 0.0f;      ///< 法線の Y の成分（極では 1 か -1）
            float m_v = 0.0f;            ///< テクスチャの v（上が 0）
            bool m_isPole = false;       ///< 極か（輪郭の最初と最後にだけ置ける。隣どうしには置かない）
        };

        /// @brief 円周の 1 つの列の向き（Y 軸から離れる向きの単位ベクトルの x と z）。
        struct ColumnDirection {
            float m_x = 0.0f;
            float m_z = 0.0f;
        };

        [[nodiscard]] bool IsPositiveFinite(float value) { return std::isfinite(value) && value > 0.0f; }

        [[nodiscard]] bool IsValidSegments(std::uint32_t segments) { return segments >= kMinMeshSegments && segments <= kMaxMeshSegments; }

        /// @brief 円周を segments に分けた列の向き（segments + 1 本。最後の列は、継ぎ目で 0 番の列と重なる）。
        /// @note  0 番の列は +Z（読み込んだときのカメラから見て奥）。列の番号が増えると、外から見て右へ進む（u が右へ増え、立方体の面と同じ向きになる）。
        ///        最後の列は 0 番の列の値をそのまま写す（sin と cos の誤差で継ぎ目の位置がずれると、輪郭線と影に細い割れ目が出るおそれがあるため）。
        [[nodiscard]] std::vector<ColumnDirection> MakeColumnDirections(std::uint32_t segments) {
            std::vector<ColumnDirection> directions;
            directions.reserve(static_cast<std::size_t>(segments) + 1);
            for (std::uint32_t j = 0; j < segments; ++j) {
                const double angle = 2.0 * std::numbers::pi * static_cast<double>(j) / static_cast<double>(segments);
                directions.push_back({ static_cast<float>(-std::sin(angle)), static_cast<float>(std::cos(angle)) });
            }
            directions.push_back(directions.front());
            return directions;
        }

        /// @brief 回転体の頂点とインデックスを足す（rings の輪どうしを帯でつなぐ）。
        /// @note  極でない輪は segments + 1 頂点（u = j / segments）。極は列ごとに 1 頂点（u は列の真ん中）にし、極の隣の帯は列ごとに三角形 1 つにする
        ///        （面積 0 の三角形を作らない）。四角は、外から見て左下、左上、右上と、左下、右上、右下の 2 つの三角形にする（立方体の面と同じ並び）。
        void AppendLathe(MeshGeometry& geometry, std::span<const LatheRing> rings, std::span<const ColumnDirection> directions) {
            const auto segments = static_cast<std::uint32_t>(directions.size() - 1);
            std::vector<std::uint32_t> ringStarts;
            ringStarts.reserve(rings.size());
            for (const LatheRing& ring : rings) {
                ringStarts.push_back(static_cast<std::uint32_t>(geometry.m_vertices.size()));
                if (ring.m_isPole) {
                    for (std::uint32_t j = 0; j < segments; ++j) {
                        const float u = (static_cast<float>(j) + 0.5f) / static_cast<float>(segments);
                        geometry.m_vertices.push_back({ { 0.0f, ring.m_y, 0.0f }, { 0.0f, ring.m_normalY, 0.0f }, { u, ring.m_v } });
                    }
                    continue;
                }
                for (std::uint32_t j = 0; j <= segments; ++j) {
                    const ColumnDirection& direction = directions[j];
                    const float u = static_cast<float>(j) / static_cast<float>(segments);
                    geometry.m_vertices.push_back({ { direction.m_x * ring.m_radius, ring.m_y, direction.m_z * ring.m_radius },
                        { direction.m_x * ring.m_normalRadial, ring.m_normalY, direction.m_z * ring.m_normalRadial }, { u, ring.m_v } });
                }
            }

            for (std::size_t k = 0; k + 1 < rings.size(); ++k) {
                const std::uint32_t top = ringStarts[k];
                const std::uint32_t bottom = ringStarts[k + 1];
                for (std::uint32_t j = 0; j < segments; ++j) {
                    if (rings[k].m_isPole) {
                        // 上の極: 左下、極、右下
                        geometry.m_indices.insert(geometry.m_indices.end(), { bottom + j, top + j, bottom + j + 1 });
                    }
                    else if (rings[k + 1].m_isPole) {
                        // 下の極: 極、左上、右上
                        geometry.m_indices.insert(geometry.m_indices.end(), { bottom + j, top + j, top + j + 1 });
                    }
                    else {
                        geometry.m_indices.insert(geometry.m_indices.end(), { bottom + j, top + j, top + j + 1, bottom + j, top + j + 1, bottom + j + 1 });
                    }
                }
            }
        }

        /// @brief 円柱の蓋（中心の頂点からの扇）を足す。縁の頂点は側面と分け、法線は +Y か -Y にする。
        /// @note  UV は、立方体の上の面（上の蓋）と下の面（下の蓋）と同じ向きの平らな投影（中心が (0.5, 0.5)）。
        void AppendCap(MeshGeometry& geometry, std::span<const ColumnDirection> directions, float radius, float y, bool isTop) {
            const auto segments = static_cast<std::uint32_t>(directions.size() - 1);
            const float normalY = isTop ? 1.0f : -1.0f;
            const auto center = static_cast<std::uint32_t>(geometry.m_vertices.size());
            geometry.m_vertices.push_back({ { 0.0f, y, 0.0f }, { 0.0f, normalY, 0.0f }, { 0.5f, 0.5f } });
            const std::uint32_t rim = center + 1;
            for (std::uint32_t j = 0; j < segments; ++j) {
                const ColumnDirection& direction = directions[j];
                // 上の蓋は、上から見て右が +X、上が +Z。下の蓋は、下から見て右が +X、上が -Z
                const float v = isTop ? 0.5f - direction.m_z * 0.5f : 0.5f + direction.m_z * 0.5f;
                geometry.m_vertices.push_back({ { direction.m_x * radius, y, direction.m_z * radius }, { 0.0f, normalY, 0.0f }, { 0.5f + direction.m_x * 0.5f, v } });
            }
            for (std::uint32_t j = 0; j < segments; ++j) {
                const std::uint32_t next = (j + 1) % segments;
                if (isTop) {
                    geometry.m_indices.insert(geometry.m_indices.end(), { center, rim + next, rim + j });
                }
                else {
                    geometry.m_indices.insert(geometry.m_indices.end(), { center, rim + j, rim + next });
                }
            }
        }

        /// @brief 立方体と平面の 1 つの面（4 頂点、三角形 2 つ）を足す。
        void AppendQuadFace(MeshGeometry& geometry, const Vector3& center, const QuadFace& face, float half) {
            const auto base = static_cast<std::uint32_t>(geometry.m_vertices.size());
            const Vector3 right = face.m_right * half;
            const Vector3 up = face.m_up * half;
            // 左下、左上、右上、右下の順。UV は面ごとにテクスチャ全体を貼り、絵の上が面の上（m_up の向き）になる
            geometry.m_vertices.push_back({ center - right - up, face.m_normal, { 0.0f, 1.0f } });
            geometry.m_vertices.push_back({ center - right + up, face.m_normal, { 0.0f, 0.0f } });
            geometry.m_vertices.push_back({ center + right + up, face.m_normal, { 1.0f, 0.0f } });
            geometry.m_vertices.push_back({ center + right - up, face.m_normal, { 1.0f, 1.0f } });
            for (const std::uint32_t index : { 0u, 1u, 2u, 0u, 2u, 3u }) {
                geometry.m_indices.push_back(base + index);
            }
        }

        /// @brief 頂点から Mesh を作る（頂点が無ければ nullptr。値の誤りの Error は TryBuild の側が出してある）。
        [[nodiscard]] std::shared_ptr<Mesh> CreateMeshFromGeometry(GraphicsDevice& device, const std::optional<MeshGeometry>& geometry) {
            if (!geometry.has_value()) {
                return nullptr;
            }
            auto mesh = std::make_shared<Mesh>();
            if (!mesh->Create(device, geometry->m_vertices, geometry->m_indices)) {
                return nullptr;
            }
            return mesh;
        }
    } // namespace

    std::optional<MeshGeometry> TryBuildCubeGeometry(float size) {
        if (!IsPositiveFinite(size)) {
            ENGINE_LOG_ERROR(std::format("failed: cube size must be positive and finite (size {}).", size));
            return std::nullopt;
        }
        const float half = size * 0.5f;
        MeshGeometry geometry;
        geometry.m_vertices.reserve(kCubeFaces.size() * 4);
        geometry.m_indices.reserve(kCubeFaces.size() * 6);
        for (const QuadFace& face : kCubeFaces) {
            AppendQuadFace(geometry, face.m_normal * half, face, half);
        }
        return geometry;
    }

    std::optional<MeshGeometry> TryBuildSphereGeometry(float radius, std::uint32_t segments) {
        if (!IsPositiveFinite(radius) || !IsValidSegments(segments)) {
            ENGINE_LOG_ERROR(std::format("failed: sphere radius must be positive and finite, and segments must be {} to {} (radius {}, segments {}).", kMinMeshSegments,
                kMaxMeshSegments, radius, segments));
            return std::nullopt;
        }
        // 緯度の帯の数。上の極（k = 0）から下の極（k = bandCount）まで、極からの角を等しく分ける
        const std::uint32_t bandCount = std::max<std::uint32_t>(2, segments / 2);
        std::vector<LatheRing> rings;
        rings.reserve(static_cast<std::size_t>(bandCount) + 1);
        rings.push_back({ .m_y = radius, .m_normalY = 1.0f, .m_v = 0.0f, .m_isPole = true });
        for (std::uint32_t k = 1; k < bandCount; ++k) {
            const double polarAngle = std::numbers::pi * static_cast<double>(k) / static_cast<double>(bandCount);
            const auto sine = static_cast<float>(std::sin(polarAngle));
            const auto cosine = static_cast<float>(std::cos(polarAngle));
            rings.push_back({ radius * cosine, radius * sine, sine, cosine, static_cast<float>(k) / static_cast<float>(bandCount) });
        }
        rings.push_back({ .m_y = -radius, .m_normalY = -1.0f, .m_v = 1.0f, .m_isPole = true });

        MeshGeometry geometry;
        AppendLathe(geometry, rings, MakeColumnDirections(segments));
        return geometry;
    }

    std::optional<MeshGeometry> TryBuildCapsuleGeometry(float radius, float height, std::uint32_t segments) {
        if (!IsPositiveFinite(radius) || !std::isfinite(height) || height < 0.0f || !IsValidSegments(segments)) {
            ENGINE_LOG_ERROR(std::format("failed: capsule radius must be positive and finite, height must not be negative (finite), and segments must be {} to {} "
                                         "(radius {}, height {}, segments {}).",
                kMinMeshSegments, kMaxMeshSegments, radius, height, segments));
            return std::nullopt;
        }
        // 胴の長さ（高さが半径の 2 倍以下なら 0 で、球と同じ形。Collider::SetCapsule と同じ）と、半球ごとの緯度の帯の数
        const float cylinderLength = std::max(0.0f, height - 2.0f * radius);
        const float halfLength = cylinderLength * 0.5f;
        const std::uint32_t capBandCount = std::max<std::uint32_t>(1, segments / 4);
        // v は、横から見た輪郭の長さ（上の半球の弧 + 胴 + 下の半球の弧）に比例させる
        const double halfArc = std::numbers::pi * 0.5 * static_cast<double>(radius);
        const double profileLength = 2.0 * halfArc + static_cast<double>(cylinderLength);
        const auto toV = [profileLength](double length) { return static_cast<float>(length / profileLength); };

        std::vector<LatheRing> rings;
        rings.reserve(static_cast<std::size_t>(capBandCount) * 2 + 2);
        rings.push_back({ .m_y = halfLength + radius, .m_normalY = 1.0f, .m_v = 0.0f, .m_isPole = true });
        // 上の半球: 極からの角を 0 から 90 度まで分ける（最後の輪が上の赤道）
        for (std::uint32_t k = 1; k <= capBandCount; ++k) {
            const double fraction = static_cast<double>(k) / static_cast<double>(capBandCount);
            const double polarAngle = std::numbers::pi * 0.5 * fraction;
            const auto sine = k == capBandCount ? 1.0f : static_cast<float>(std::sin(polarAngle));
            const auto cosine = k == capBandCount ? 0.0f : static_cast<float>(std::cos(polarAngle));
            rings.push_back({ halfLength + radius * cosine, radius * sine, sine, cosine, toV(halfArc * fraction) });
        }
        // 胴があれば、下の赤道の輪を足す（上の赤道との間が胴の帯）。無ければ、上の赤道の輪を下の半球と共有する
        if (cylinderLength > 0.0f) {
            rings.push_back({ -halfLength, radius, 1.0f, 0.0f, toV(halfArc + static_cast<double>(cylinderLength)) });
        }
        // 下の半球: 赤道からの角を 0 から 90 度まで分ける（最後が下の極）
        for (std::uint32_t k = 1; k < capBandCount; ++k) {
            const double fraction = static_cast<double>(k) / static_cast<double>(capBandCount);
            const double latitude = std::numbers::pi * 0.5 * fraction;
            const auto cosine = static_cast<float>(std::cos(latitude));
            const auto sine = static_cast<float>(std::sin(latitude));
            rings.push_back({ -halfLength - radius * sine, radius * cosine, cosine, -sine, toV(halfArc + static_cast<double>(cylinderLength) + halfArc * fraction) });
        }
        rings.push_back({ .m_y = -halfLength - radius, .m_normalY = -1.0f, .m_v = 1.0f, .m_isPole = true });

        MeshGeometry geometry;
        AppendLathe(geometry, rings, MakeColumnDirections(segments));
        return geometry;
    }

    std::optional<MeshGeometry> TryBuildCylinderGeometry(float radius, float height, std::uint32_t segments) {
        if (!IsPositiveFinite(radius) || !IsPositiveFinite(height) || !IsValidSegments(segments)) {
            ENGINE_LOG_ERROR(std::format("failed: cylinder radius and height must be positive and finite, and segments must be {} to {} (radius {}, height {}, segments {}).",
                kMinMeshSegments, kMaxMeshSegments, radius, height, segments));
            return std::nullopt;
        }
        const float halfHeight = height * 0.5f;
        const std::vector<ColumnDirection> directions = MakeColumnDirections(segments);
        // 側面: 上の輪と下の輪の帯 1 つ（法線は Y 軸から離れる向き）
        const std::array<LatheRing, 2> sideRings = { {
            { halfHeight, radius, 1.0f, 0.0f, 0.0f },
            { -halfHeight, radius, 1.0f, 0.0f, 1.0f },
        } };
        MeshGeometry geometry;
        AppendLathe(geometry, sideRings, directions);
        AppendCap(geometry, directions, radius, halfHeight, true);
        AppendCap(geometry, directions, radius, -halfHeight, false);
        return geometry;
    }

    std::optional<MeshGeometry> TryBuildPlaneGeometry(float size) {
        if (!IsPositiveFinite(size)) {
            ENGINE_LOG_ERROR(std::format("failed: plane size must be positive and finite (size {}).", size));
            return std::nullopt;
        }
        MeshGeometry geometry;
        AppendQuadFace(geometry, Vector3::Zero(), kCubeFaces[kCubeTopFaceIndex], size * 0.5f);
        return geometry;
    }

    std::optional<MeshGeometry> TryBuildTorusGeometry(float majorRadius, float minorRadius, std::uint32_t segments) {
        if (!IsPositiveFinite(majorRadius) || !IsPositiveFinite(minorRadius) || minorRadius >= majorRadius || !IsValidSegments(segments)) {
            ENGINE_LOG_ERROR(std::format("failed: torus radii must be positive and finite with minorRadius < majorRadius, and segments must be {} to {} "
                                         "(majorRadius {}, minorRadius {}, segments {}).",
                kMinMeshSegments, kMaxMeshSegments, majorRadius, minorRadius, segments));
            return std::nullopt;
        }
        // 輪の周りの列（u）は回転体と同じ向き。管の周りの段（v）は、穴の側（v = 0）から上（0.25）、外側（0.5）、下（0.75）の順に回る
        // （外から見て、v が下へ増える。段の最後は 0 番の段の値をそのまま写す）
        const std::vector<ColumnDirection> columns = MakeColumnDirections(segments);
        std::vector<std::pair<float, float>> tubeRows; // 管の中心から離れる向きの、輪の外向きの成分と Y の成分
        tubeRows.reserve(static_cast<std::size_t>(segments) + 1);
        for (std::uint32_t k = 0; k < segments; ++k) {
            const double angle = 2.0 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(segments);
            tubeRows.emplace_back(static_cast<float>(-std::cos(angle)), static_cast<float>(std::sin(angle)));
        }
        tubeRows.push_back(tubeRows.front());

        const std::uint32_t stride = segments + 1;
        MeshGeometry geometry;
        geometry.m_vertices.reserve(static_cast<std::size_t>(stride) * stride);
        geometry.m_indices.reserve(static_cast<std::size_t>(segments) * segments * 6);
        for (std::uint32_t k = 0; k <= segments; ++k) {
            const auto [outward, up] = tubeRows[k];
            const float ringDistance = majorRadius + minorRadius * outward;
            const float v = static_cast<float>(k) / static_cast<float>(segments);
            for (std::uint32_t i = 0; i <= segments; ++i) {
                const ColumnDirection& column = columns[i];
                const float u = static_cast<float>(i) / static_cast<float>(segments);
                geometry.m_vertices.push_back({ { column.m_x * ringDistance, minorRadius * up, column.m_z * ringDistance },
                    { column.m_x * outward, up, column.m_z * outward }, { u, v } });
            }
        }
        for (std::uint32_t k = 0; k < segments; ++k) {
            const std::uint32_t top = k * stride;
            const std::uint32_t bottom = top + stride;
            for (std::uint32_t i = 0; i < segments; ++i) {
                geometry.m_indices.insert(geometry.m_indices.end(), { bottom + i, top + i, top + i + 1, bottom + i, top + i + 1, bottom + i + 1 });
            }
        }
        return geometry;
    }

    std::shared_ptr<Mesh> CreateCubeMesh(GraphicsDevice& device, float size) { return CreateMeshFromGeometry(device, TryBuildCubeGeometry(size)); }

    std::shared_ptr<Mesh> CreateSphereMesh(GraphicsDevice& device, float radius, std::uint32_t segments) {
        return CreateMeshFromGeometry(device, TryBuildSphereGeometry(radius, segments));
    }

    std::shared_ptr<Mesh> CreateCapsuleMesh(GraphicsDevice& device, float radius, float height, std::uint32_t segments) {
        return CreateMeshFromGeometry(device, TryBuildCapsuleGeometry(radius, height, segments));
    }

    std::shared_ptr<Mesh> CreateCylinderMesh(GraphicsDevice& device, float radius, float height, std::uint32_t segments) {
        return CreateMeshFromGeometry(device, TryBuildCylinderGeometry(radius, height, segments));
    }

    std::shared_ptr<Mesh> CreatePlaneMesh(GraphicsDevice& device, float size) { return CreateMeshFromGeometry(device, TryBuildPlaneGeometry(size)); }

    std::shared_ptr<Mesh> CreateTorusMesh(GraphicsDevice& device, float majorRadius, float minorRadius, std::uint32_t segments) {
        return CreateMeshFromGeometry(device, TryBuildTorusGeometry(majorRadius, minorRadius, segments));
    }
} // namespace Engine
