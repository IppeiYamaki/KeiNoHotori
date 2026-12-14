#include "Engine/Graphics/Procedural/GrassClumpMesh.h"

#include <cmath>
#include <format>
#include <numbers>

#include "Engine/Graphics/Procedural/ProceduralRandom.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 草の株の乱数の列の番号（木の列 1〜12 と重ねない）。
        constexpr std::uint32_t kGrassStream = 13;
        /// @brief 葉の枚数の最大。
        constexpr std::uint32_t kMaxBlades = 32;

        [[nodiscard]] bool IsValidDesc(const GrassClumpDesc& desc) {
            return desc.m_minBlades >= 1 && desc.m_maxBlades >= desc.m_minBlades && desc.m_maxBlades <= kMaxBlades && std::isfinite(desc.m_radius) &&
                   desc.m_radius >= 0.0f && std::isfinite(desc.m_minHeight) && desc.m_minHeight > 0.0f && std::isfinite(desc.m_maxHeight) &&
                   desc.m_maxHeight >= desc.m_minHeight && std::isfinite(desc.m_width) && desc.m_width > 0.0f && std::isfinite(desc.m_bend) && desc.m_bend >= 0.0f &&
                   desc.m_bend <= 2.0f && desc.m_segments >= 2 && desc.m_segments <= 8;
        }
    } // namespace

    std::optional<TreeMeshLod> TryGenerateGrassClump(const GrassClumpDesc& desc, std::uint32_t seed) {
        if (!IsValidDesc(desc)) {
            ENGINE_LOG_ERROR(std::format("failed: grass clump description is out of range (blades {} to {}, radius {}, height {} to {}, width {}, bend {}, segments {}).",
                desc.m_minBlades, desc.m_maxBlades, desc.m_radius, desc.m_minHeight, desc.m_maxHeight, desc.m_width, desc.m_bend, desc.m_segments));
            return std::nullopt;
        }
        ProceduralRandom random(seed, kGrassStream);
        const std::uint32_t bladeCount = desc.m_minBlades + static_cast<std::uint32_t>(random.NextInt(static_cast<int>(desc.m_maxBlades - desc.m_minBlades + 1)));
        const std::uint32_t segments = desc.m_segments;
        TreeMeshLod mesh;
        mesh.m_vertices.reserve(static_cast<std::size_t>(bladeCount) * (segments * 2 + 1));
        mesh.m_indices.reserve(static_cast<std::size_t>(bladeCount) * ((segments - 1) * 6 + 3));
        const Vector3 up = Vector3::Up();
        for (std::uint32_t blade = 0; blade < bladeCount; ++blade) {
            // 乱数は 1 つずつ名前のある値に受ける（引く順を決めておく）
            const float rootAngle = static_cast<float>(random.NextUnit() * 2.0 * std::numbers::pi);
            const float rootDistance = desc.m_radius * static_cast<float>(std::sqrt(random.NextUnit()));
            const float facing = static_cast<float>(random.NextUnit() * 2.0 * std::numbers::pi);
            const float height = desc.m_minHeight + (desc.m_maxHeight - desc.m_minHeight) * static_cast<float>(random.NextUnit());
            const float bendAmount = desc.m_bend * (0.5f + static_cast<float>(random.NextUnit()));
            const float colorValue = static_cast<float>(random.NextSigned());
            const float bladeRandom = static_cast<float>(random.NextUnit());
            const float phase = static_cast<float>(random.NextUnit());
            const Vector3 root(std::cos(rootAngle) * rootDistance, 0.0f, std::sin(rootAngle) * rootDistance);
            const Vector3 side(std::cos(facing), 0.0f, std::sin(facing));  // 幅の向き
            const Vector3 lean(-std::sin(facing), 0.0f, std::cos(facing)); // 倒れる向き（幅に垂直な横）
            const auto first = static_cast<std::uint32_t>(mesh.m_vertices.size());
            for (std::uint32_t level = 0; level <= segments; ++level) {
                const float t = static_cast<float>(level) / static_cast<float>(segments);
                const Vector3 center = root + lean * (bendAmount * height * t * t) + up * (height * t);
                const Vector3 tangent = (lean * (2.0f * bendAmount * height * t) + up * height).Normalized();
                const Vector3 normal = side.Cross(tangent).Normalized();
                const float halfWidth = desc.m_width * 0.5f * (1.0f - t);
                TreeVertex vertex;
                vertex.m_center = center;
                vertex.m_normal = normal;
                vertex.m_anchor = root;
                vertex.m_growStart = 0.0f;
                vertex.m_growEnd = 0.0f;
                vertex.m_death = kTreeNeverDies;
                vertex.m_tipFraction = 1.0f;
                vertex.m_phase = phase;
                vertex.m_leafWeight = t;
                vertex.m_kind = static_cast<float>(static_cast<std::uint8_t>(TreeVertexKind::Leaf));
                vertex.m_random = bladeRandom;
                vertex.m_shade = 0.55f + 0.45f * t;
                vertex.m_colorValue = colorValue;
                if (level < segments) {
                    vertex.m_offset = side * -halfWidth;
                    vertex.m_texCoord = Vector2(0.0f, 1.0f - t);
                    mesh.m_vertices.push_back(vertex);
                    vertex.m_offset = side * halfWidth;
                    vertex.m_texCoord = Vector2(1.0f, 1.0f - t);
                    mesh.m_vertices.push_back(vertex);
                }
                else {
                    vertex.m_offset = Vector3::Zero(); // 先は 1 点に閉じる
                    vertex.m_texCoord = Vector2(0.5f, 0.0f);
                    mesh.m_vertices.push_back(vertex);
                }
            }
            // 節の間は四角（2 つの三角形）、最後の節は三角形 1 つ。表は葉の面の向き（幅の向き × 伸びる向き）
            for (std::uint32_t level = 0; level + 1 < segments; ++level) {
                const std::uint32_t left = first + level * 2;
                const std::uint32_t right = left + 1;
                const std::uint32_t nextLeft = left + 2;
                const std::uint32_t nextRight = left + 3;
                for (const std::uint32_t index : { left, right, nextLeft, right, nextRight, nextLeft }) {
                    mesh.m_indices.push_back(index);
                }
            }
            const std::uint32_t lastLeft = first + (segments - 1) * 2;
            for (const std::uint32_t index : { lastLeft, lastLeft + 1, lastLeft + 2 }) {
                mesh.m_indices.push_back(index);
            }
        }
        mesh.m_cardIndexCount = static_cast<std::uint32_t>(mesh.m_indices.size());
        mesh.m_cardAliveIndexCount = mesh.m_cardIndexCount;
        mesh.m_leafTriangleCount = mesh.m_cardIndexCount / 3;
        return mesh;
    }
} // namespace Engine
