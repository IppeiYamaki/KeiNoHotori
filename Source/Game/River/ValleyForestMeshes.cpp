#include "Game/River/ValleyForestMeshes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <utility>

#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshPrimitives.h"
#include "Engine/Graphics/Procedural/RockGenerator.h"
#include "Engine/Graphics/Procedural/TreeGenerator.h"
#include "Engine/Graphics/Procedural/TreeType.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"

namespace {
    constexpr float kPi = 3.14159265f;
    /// @brief 広葉樹の葉の大きさと数の倍率（h2-1。カエデに近い細かい葉にする）。
    constexpr double kBroadleafLeafSizeScale = 0.7;
    constexpr double kBroadleafLeafCountScale = 1.5;
    /// @brief 広葉樹の根元の張りの強さと高さ（m。h2 の幹の直し）。
    constexpr double kBroadleafFlare = 1.2;
    constexpr double kBroadleafFlareHeight = 1.6;
    /// @brief 杉の高さと幹の太さの倍率（木の直し）。
    constexpr double kSugiHeightScale = 1.25;
    constexpr double kSugiRadiusScale = 1.5;

    /// @brief 落ち葉の散らばり 1 つの網を作る（L1）。葉は 1 枚ずつ、少し反った板（長さの向きに 3 つ、幅の向きに 1 つに割る）にし、
    ///        向き・大きさ・形と色（帳の枡）を乱数で変え、後の葉ほど少し高くして重ねる。法線は上。絵の枡は、行が形、列が色。
    [[nodiscard]] std::shared_ptr<Engine::Mesh> CreateLeafLitterMesh(Engine::GraphicsDevice& device, std::uint32_t seed, std::uint32_t leafCount) {
        constexpr std::uint32_t kAlong = 3;
        constexpr float kCellUv = 0.25f;
        std::uint32_t state = seed * 747796405u + 2891336453u;
        const auto next = [&state]() {
            state = state * 1664525u + 1013904223u;
            return static_cast<float>(state >> 8) / 16777216.0f;
        };
        std::vector<Engine::VertexPositionNormalTexture> vertices;
        std::vector<std::uint32_t> indices;
        for (std::uint32_t leaf = 0; leaf < leafCount; ++leaf) {
            const float radius = ValleyForestMeshes::kLeafLitterRadius * std::sqrt(next());
            const float angle = next() * 2.0f * kPi;
            const float centerX = std::sin(angle) * radius;
            const float centerZ = std::cos(angle) * radius;
            const float length = 0.06f + 0.06f * next();
            const float yaw = next() * 2.0f * kPi;
            const float lift = 0.003f + 0.02f * static_cast<float>(leaf) / static_cast<float>(leafCount) + 0.002f * next();
            const float curl = (next() - 0.3f) * 0.25f * length; // 多くは先と付け根が少し上へ反る
            const float roll = (next() - 0.5f) * 0.3f * length;  // 横の傾き
            const auto shape = static_cast<std::uint32_t>(std::min(next() * 4.0f, 3.0f));
            const float colorPick = next();
            const std::uint32_t color = colorPick < 0.35f ? 0u : colorPick < 0.55f ? 1u : colorPick < 0.70f ? 2u : 3u;
            const float cosYaw = std::cos(yaw);
            const float sinYaw = std::sin(yaw);
            const auto first = static_cast<std::uint32_t>(vertices.size());
            for (std::uint32_t a = 0; a <= kAlong; ++a) {
                const float t = static_cast<float>(a) / static_cast<float>(kAlong);
                for (std::uint32_t b = 0; b <= 1; ++b) {
                    const float s = static_cast<float>(b) - 0.5f;
                    const float along = (t - 0.5f) * length;
                    const float across = s * length;
                    const float bend = (2.0f * t - 1.0f) * (2.0f * t - 1.0f);
                    Engine::VertexPositionNormalTexture vertex;
                    vertex.m_position = Engine::Vector3(centerX + along * cosYaw - across * sinYaw, lift + curl * bend + roll * s * 2.0f, centerZ + along * sinYaw + across * cosYaw);
                    vertex.m_normal = Engine::Vector3(0.0f, 1.0f, 0.0f);
                    vertex.m_texCoord = Engine::Vector2((static_cast<float>(color) + s + 0.5f) * kCellUv, (static_cast<float>(shape) + 1.0f - t) * kCellUv);
                    vertices.push_back(vertex);
                }
            }
            for (std::uint32_t a = 0; a < kAlong; ++a) {
                const std::uint32_t i0 = first + a * 2;
                indices.insert(indices.end(), { i0, i0 + 1, i0 + 2, i0 + 1, i0 + 3, i0 + 2 }); // 上から見て時計回り（表が上）
            }
        }
        auto mesh = std::make_shared<Engine::Mesh>();
        return mesh->Create(device, vertices, indices) ? mesh : nullptr;
    }

    /// @brief 広葉樹の型（コナラの型を元に、幹の高さ・太さ・曲がりと樹冠の大きさを替える。木の直し）。
    [[nodiscard]] Engine::TreeType MakeBroadleafType(double height, double radius, double bend, double lean, double crownRadius, double crownBase) {
        Engine::TreeType type = Engine::MakeTreeTypePreset(Engine::TreeTypePreset::Konara);
        type.Set(Engine::TreeParam::LeafSize, type.Get(Engine::TreeParam::LeafSize) * kBroadleafLeafSizeScale);
        type.Set(Engine::TreeParam::LeafPerNode, type.Get(Engine::TreeParam::LeafPerNode) * kBroadleafLeafCountScale);
        type.Set(Engine::TreeParam::TrunkHeight, height);
        type.Set(Engine::TreeParam::TrunkRadius, radius);
        type.Set(Engine::TreeParam::TrunkBend, bend);
        type.Set(Engine::TreeParam::TrunkLean, lean);
        type.Set(Engine::TreeParam::CrownRadius, crownRadius);
        type.Set(Engine::TreeParam::CrownBase, crownBase);
        // 根元を張り出させる（h2 の幹の直し。地を這う根は形が無いので、N に頼む候補）
        type.Set(Engine::TreeParam::TrunkFlare, kBroadleafFlare);
        type.Set(Engine::TreeParam::TrunkFlareHeight, kBroadleafFlareHeight);
        return type;
    }
    /// @brief 型ごとの形の種。
    constexpr std::uint32_t kBroadleafSeed = 500;
    constexpr std::uint32_t kSugiSeed = 600;
    constexpr std::uint32_t kShrubSeed = 700;

    /// @brief 木の Mesh の添字の範囲を、別の Mesh にする（FW12 の写真の場面の森と同じ作り。葉の板は v を反転する）。
    [[nodiscard]] std::shared_ptr<Engine::Mesh> CreateRangeMesh(Engine::GraphicsDevice& device, const Engine::TreeMeshLod& lod, std::uint32_t start, std::uint32_t count, bool flipV) {
        if (count == 0) {
            return nullptr;
        }
        std::vector<std::uint32_t> remap(lod.m_vertices.size(), UINT32_MAX);
        std::vector<Engine::VertexPositionNormalTexture> vertices;
        std::vector<std::uint32_t> indices;
        indices.reserve(count);
        for (std::uint32_t i = start; i < start + count; ++i) {
            const std::uint32_t source = lod.m_indices[i];
            if (remap[source] == UINT32_MAX) {
                remap[source] = static_cast<std::uint32_t>(vertices.size());
                const Engine::TreeVertex& from = lod.m_vertices[source];
                Engine::VertexPositionNormalTexture vertex;
                vertex.m_position = from.m_center + from.m_offset;
                vertex.m_normal = from.m_normal;
                const bool isCard = from.m_kind != 0.0f;
                vertex.m_texCoord = Engine::Vector2(from.m_texCoord.x, flipV && isCard ? 1.0f - from.m_texCoord.y : from.m_texCoord.y);
                vertices.push_back(vertex);
            }
            indices.push_back(remap[source]);
        }
        auto mesh = std::make_shared<Engine::Mesh>();
        return mesh->Create(device, vertices, indices) ? mesh : nullptr;
    }

    /// @brief 木の型 1 つから、変種ごとの 3 段の樹皮と葉の Mesh を作る（形の無い段は、1 つ細かい段の形を使う）。
    [[nodiscard]] bool TryCreateTreeMeshes(Engine::GraphicsDevice& device, const Engine::TreeType& type, std::uint32_t seed, std::uint32_t variantCount, ValleyTreeMeshes& meshes) {
        for (std::uint32_t variant = 0; variant < variantCount; ++variant) {
            const Engine::TreeModelData tree = Engine::GenerateTree(type, seed + variant);
            std::array<std::shared_ptr<Engine::Mesh>, ValleyTreeMeshes::kLodCount> bark;
            std::array<std::shared_ptr<Engine::Mesh>, ValleyTreeMeshes::kLodCount> leaves;
            for (std::size_t lod = 0; lod < ValleyTreeMeshes::kLodCount; ++lod) {
                if (tree.m_lods[lod].has_value()) {
                    const Engine::TreeMeshLod& data = *tree.m_lods[lod];
                    bark[lod] = CreateRangeMesh(device, data, 0, data.m_barkAliveIndexCount, true);
                    leaves[lod] = CreateRangeMesh(device, data, data.m_barkIndexCount, data.m_cardAliveIndexCount, true);
                }
                if (bark[lod] == nullptr && lod > 0) {
                    bark[lod] = bark[lod - 1];
                }
                if (leaves[lod] == nullptr && lod > 0) {
                    leaves[lod] = leaves[lod - 1];
                }
                if (bark[lod] == nullptr || leaves[lod] == nullptr) {
                    return false;
                }
            }
            meshes.m_bark.push_back(std::move(bark));
            meshes.m_leaves.push_back(std::move(leaves));
        }
        return true;
    }

} // namespace


std::optional<ValleyForestMeshes> TryCreateValleyForestMeshes(Engine::GraphicsDevice& device, [[maybe_unused]] const ValleyForest& forest) {
    ValleyForestMeshes meshes;
    // 広葉樹は大木 4 つの後に中くらいの木 2 つを並べる（置いた物の変種の番号と同じ並び）
    // 広葉樹は巨木・大木・中くらいの木・細い木の順に並べる（置いた物の変種の番号と同じ並び。h2b-11）
    const Engine::TreeType giant = MakeBroadleafType(28.0, 0.8, 0.2, 2.0, 11.0, 0.5);
    const Engine::TreeType big = MakeBroadleafType(24.0, 0.55, 0.25, 3.0, 9.0, 0.45);
    const Engine::TreeType medium = MakeBroadleafType(17.0, 0.32, 0.4, 4.0, 6.0, 0.4);
    const Engine::TreeType thin = MakeBroadleafType(13.5, 0.16, 0.35, 5.0, 3.5, 0.55);
    // 目線の高さの葉の木（h2b-12）: 中低木（高さ 3.2 m、地面から 0.5 m で枝分かれ）と、樹冠の始まりを下げた中くらいの木と細い木
    const Engine::TreeType understory = MakeBroadleafType(3.2, 0.08, 0.3, 6.0, 1.6, 0.15);
    const Engine::TreeType lowMedium = MakeBroadleafType(17.0, 0.32, 0.4, 4.0, 6.0, 0.18);
    const Engine::TreeType lowThin = MakeBroadleafType(13.5, 0.16, 0.35, 5.0, 3.5, 0.2);
    Engine::TreeType sugi = Engine::MakeTreeTypePreset(Engine::TreeTypePreset::Sugi);
    sugi.Set(Engine::TreeParam::TrunkHeight, sugi.Get(Engine::TreeParam::TrunkHeight) * kSugiHeightScale);
    sugi.Set(Engine::TreeParam::TrunkRadius, sugi.Get(Engine::TreeParam::TrunkRadius) * kSugiRadiusScale);
    Engine::TreeType shrub = Engine::MakeTreeTypePreset(Engine::TreeTypePreset::Tsutsuji);
    shrub.Set(Engine::TreeParam::FlowerDensity, 0.0); // 花は付けない（h2-5）
    if (!TryCreateTreeMeshes(device, giant, kBroadleafSeed + 80u, ValleyForest::kGiantVariantCount, meshes.m_broadleaf) ||
        !TryCreateTreeMeshes(device, big, kBroadleafSeed, ValleyForest::kBigVariantCount, meshes.m_broadleaf) ||
        !TryCreateTreeMeshes(device, medium, kBroadleafSeed + 50u, ValleyForest::kMediumVariantCount, meshes.m_broadleaf) ||
        !TryCreateTreeMeshes(device, thin, kBroadleafSeed + 90u, ValleyForest::kThinVariantCount, meshes.m_broadleaf) ||
        !TryCreateTreeMeshes(device, sugi, kSugiSeed, ValleyForest::kSugiVariantCount, meshes.m_sugi) ||
        !TryCreateTreeMeshes(device, shrub, kShrubSeed, ValleyForest::kShrubVariantCount, meshes.m_shrub) ||
        !TryCreateTreeMeshes(device, understory, kBroadleafSeed + 120u, ValleyForest::kUnderstoryVariantCount, meshes.m_understory) ||
        !TryCreateTreeMeshes(device, lowMedium, kBroadleafSeed + 150u, 1, meshes.m_understory) ||
        !TryCreateTreeMeshes(device, lowThin, kBroadleafSeed + 160u, 1, meshes.m_understory)) {
        return std::nullopt;
    }
    std::optional<ForestBarkTextures> bark = TryCreateForestBarkTextures(device);
    if (!bark.has_value()) {
        return std::nullopt;
    }
    meshes.m_bark = std::move(*bark);
    // 林床の岩（N の手続きの岩。変種ごとに大きさと種と切り口を変え、平たい 2 つは上を平らにして岩棚にする。底を y = 0 にそろえる。h2b-6）
    for (std::uint32_t variant = 0; variant < ValleyForest::kRockVariantCount; ++variant) {
        Engine::RockShapeDesc desc;
        desc.m_seed = 211u + variant;
        desc.m_size = Engine::Vector3(ValleyForest::kRockRadii[variant][0], ValleyForest::kRockRadii[variant][1], ValleyForest::kRockRadii[variant][2]);
        desc.m_cutCount = 2u + variant % 4u;
        desc.m_noiseAmount = 0.2f;
        desc.m_topFlatten = variant >= 4 ? 0.45f : 0.0f;
        std::array<std::shared_ptr<Engine::Mesh>, ValleyTreeMeshes::kLodCount> lods;
        for (std::uint32_t lod = 0; lod < Engine::kRockLodCount && lod < ValleyTreeMeshes::kLodCount; ++lod) {
            std::optional<Engine::MeshGeometry> geometry = Engine::TryGenerateRockGeometry(desc, lod);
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
            lods[lod] = std::make_shared<Engine::Mesh>();
            if (!lods[lod]->Create(device, geometry->m_vertices, geometry->m_indices)) {
                return std::nullopt;
            }
        }
        meshes.m_rocks.push_back(std::move(lods));
    }
    // 落ち葉の散らばり（L1）: 変種ごとに種を変え、段 1 は同じ種で葉を減らした物
    for (std::uint32_t variant = 0; variant < ValleyForest::kLitterVariantCount; ++variant) {
        std::array<std::shared_ptr<Engine::Mesh>, ValleyTreeMeshes::kLodCount> lods;
        lods[0] = CreateLeafLitterMesh(device, 601u + variant, ValleyForestMeshes::kLeafLitterLeafCount);
        lods[1] = CreateLeafLitterMesh(device, 601u + variant, ValleyForestMeshes::kLeafLitterLodLeafCount);
        if (lods[0] == nullptr || lods[1] == nullptr) {
            return std::nullopt;
        }
        meshes.m_leafLitter.push_back(std::move(lods));
    }
    return meshes;
}
