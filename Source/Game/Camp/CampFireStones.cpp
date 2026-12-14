#include "Game/Camp/CampFireStones.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

#include "Engine/Graphics/MeshPrimitives.h"
#include "Engine/Graphics/Procedural/RockGenerator.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Game/Camp/CampLayout.h"

namespace {
    /// @brief 種と番号から決まる 0〜1 の値（CampFire.cpp の Random01 と同じ式。石の並びと見た目を変えないため）。
    [[nodiscard]] float Random01(std::uint32_t seed, std::uint32_t index) {
        std::uint32_t h = seed * 747796405u + index * 2891336453u + 1442695041u;
        h ^= h >> 16;
        h *= 2246822519u;
        h ^= h >> 13;
        h *= 3266489917u;
        h ^= h >> 16;
        return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
    }
} // namespace

namespace CampFireStones {
    std::optional<Engine::MeshGeometry> TryMakeGeometry(std::uint32_t variant) {
        // 手続きの岩（割れた切り口のある形）を、幅 1 m で作る。変種ごとに種と切り口の数と縦横の比を変える
        Engine::RockShapeDesc desc;
        desc.m_seed = 911u + variant * 7u;
        desc.m_size = Engine::Vector3(0.5f, 0.3f + 0.05f * static_cast<float>(variant % 3), 0.38f + 0.04f * static_cast<float>(variant % 4));
        desc.m_cutCount = 3u + variant % 3u;
        desc.m_noiseAmount = 0.25f;
        std::optional<Engine::MeshGeometry> geometry = Engine::TryGenerateRockGeometry(desc, 0);
        if (!geometry.has_value()) {
            return std::nullopt;
        }
        float bottom = 0.0f;
        for (const Engine::VertexPositionNormalTexture& vertex : geometry->m_vertices) {
            bottom = std::min(bottom, vertex.m_position.y);
        }
        for (Engine::VertexPositionNormalTexture& vertex : geometry->m_vertices) {
            vertex.m_position.y -= bottom;
        }
        return geometry;
    }

    std::vector<CampFireStone> ComputePlacements() {
        std::vector<CampFireStone> stones;
        stones.reserve(static_cast<std::size_t>(kCount));
        for (int i = 0; i < kCount; ++i) {
            const auto key = static_cast<std::uint32_t>(i);
            const float angle = Engine::Math::kPi * 2.0f * (static_cast<float>(i) + 0.3f * (Random01(501u, key) - 0.5f)) / static_cast<float>(kCount);
            const float ring = CampLayout::kStoneRingRadius + kJitter * (Random01(503u, key) * 2.0f - 1.0f);
            CampFireStone stone;
            stone.m_width = kMinWidth + (kMaxWidth - kMinWidth) * Random01(507u, key);
            stone.m_variant = static_cast<std::uint32_t>(Random01(509u, key) * static_cast<float>(kVariantCount)) % kVariantCount;
            // 横に寝かせた長い向きを輪に沿わせ、少し傾けて沈める
            const Engine::Quaternion yaw =
                Engine::Quaternion::FromAxisAngle(Engine::Vector3::Up(), -angle + Engine::Math::kPi * 0.5f + 0.5f * (Random01(511u, key) - 0.5f));
            const Engine::Quaternion tilt =
                Engine::Quaternion::FromAxisAngle(Engine::Vector3(std::cos(angle), 0.0f, std::sin(angle)), 0.35f * (Random01(513u, key) - 0.5f));
            stone.m_rotation = tilt * yaw;
            stone.m_offset = Engine::Vector3(std::cos(angle) * ring, -0.02f - 0.03f * Random01(517u, key), std::sin(angle) * ring);
            stones.push_back(stone);
        }
        return stones;
    }

    std::optional<float> TryComputeOuterRadius() {
        std::vector<Engine::MeshGeometry> shapes;
        for (std::uint32_t variant = 0; variant < kVariantCount; ++variant) {
            std::optional<Engine::MeshGeometry> geometry = TryMakeGeometry(variant);
            if (!geometry.has_value()) {
                return std::nullopt;
            }
            shapes.push_back(std::move(*geometry));
        }
        float outer = 0.0f;
        for (const CampFireStone& stone : ComputePlacements()) {
            for (const Engine::VertexPositionNormalTexture& vertex : shapes[stone.m_variant].m_vertices) {
                const Engine::Vector3 position = stone.m_offset + stone.m_rotation.Rotate(vertex.m_position * stone.m_width);
                outer = std::max(outer, std::hypot(position.x, position.z));
            }
        }
        return outer;
    }
} // namespace CampFireStones
