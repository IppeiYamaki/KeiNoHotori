#include "Game/River/ValleyForestScene.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Model.h"
#include "Engine/Graphics/Procedural/RockGenerator.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/Vegetation/VegetationInstances.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/Components/VegetationComponent.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/River/ValleyTerrain.h"

namespace {
    /// @brief 葉の板の絵（FW12 の Game の自作の絵を写した物。h2-2）。
    constexpr std::string_view kLeafTexturePath = "Textures/Vegetation/PhotoLeaf.png";
    /// @brief シダの株のモデルと軽い段（手元の CC0 の写真の葉 1 枚を MeshReduce で軽くし、LT の make_fern_clumps.py で根元から放射状に並べた株。h2b-8）。
    // シダの株のモデル（ほかの AI が作った物。モデルの見直し 2 回目）: 種類の割合（4 割・5 割・1 割）に、中くらい・小さい・大きい株を当てる
    constexpr std::array<std::string_view, 3> kFloorModelPaths{ "Models/Forest/Fern/FernClump_03.glb", "Models/Forest/Fern/FernClump_02.glb", "Models/Forest/Fern/FernClump_01.glb" };
    constexpr std::array<std::string_view, 3> kFloorModelLodPaths{ "Models/Forest/Fern/FernClump_03_LOD1.glb", "Models/Forest/Fern/FernClump_02_LOD1.glb",
        "Models/Forest/Fern/FernClump_01_LOD1.glb" };
    /// @brief 苔の塊のモデル（6 つ）と軽い段、段の距離（m）。
    constexpr std::array<std::string_view, ValleyForest::kMossVariantCount> kMossModelPaths{ "Models/Forest/Moss/MossClump_01.glb", "Models/Forest/Moss/MossClump_02.glb",
        "Models/Forest/Moss/MossClump_03.glb", "Models/Forest/Moss/MossClump_04.glb", "Models/Forest/Moss/MossClump_05.glb", "Models/Forest/Moss/MossClump_06.glb" };
    constexpr std::array<std::string_view, ValleyForest::kMossVariantCount> kMossModelLodPaths{ "Models/Forest/Moss/MossClump_01_LOD1.glb",
        "Models/Forest/Moss/MossClump_02_LOD1.glb", "Models/Forest/Moss/MossClump_03_LOD1.glb", "Models/Forest/Moss/MossClump_04_LOD1.glb",
        "Models/Forest/Moss/MossClump_05_LOD1.glb", "Models/Forest/Moss/MossClump_06_LOD1.glb" };
    constexpr float kMossLodDistance = 15.0f;
    /// @brief 倒木のモデル（ほかの AI が作った形と絵をそのまま使う。モデルの見直し 4 回目）と描く距離（m）。
    constexpr std::array<std::string_view, ValleyForest::kLogVariantCount> kLogModelPaths{ "Models/Forest/FallenLog/MossyFallenLog_01.glb",
        "Models/Forest/FallenLog/MossyFallenLog_02.glb", "Models/Forest/FallenLog/MossyFallenLog_03.glb", "Models/Forest/FallenLog/MossyFallenLog_04.glb",
        "Models/Forest/FallenLog/MossyFallenLog_05.glb" };
    constexpr float kLogMaxDistance = 200.0f;
    /// @brief 切り株（①・②・⑤）と、立ち枯れ・折れた幹（③・④・⑥）、落ちた枝、落ち葉のモデル（モデルの見直し 4 回目）。軽い段は名前に _LOD1 を足した物。
    constexpr std::array<std::string_view, ValleyForest::kStumpVariantCount> kStumpModelPaths{ "Models/Forest/Stump/ForestStump_01", "Models/Forest/Stump/ForestStump_02",
        "Models/Forest/Stump/ForestStump_05" };
    constexpr std::array<std::string_view, ValleyForest::kSnagVariantCount> kSnagModelPaths{ "Models/Forest/Stump/ForestStump_03", "Models/Forest/Stump/ForestStump_04",
        "Models/Forest/Stump/ForestStump_06" };
    constexpr std::array<std::string_view, ValleyForest::kBranchVariantCount> kBranchModelPaths{ "Models/Forest/FallenBranch/FallenBranch_01",
        "Models/Forest/FallenBranch/FallenBranch_02", "Models/Forest/FallenBranch/FallenBranch_03", "Models/Forest/FallenBranch/FallenBranch_04",
        "Models/Forest/FallenBranch/FallenBranch_05", "Models/Forest/FallenBranch/FallenBranch_06" };
    /// @brief 1 枚ずつの落ち葉の絵の帳（自作。LT の make_leaf_litter.py。手の確かめの指摘 5〜7 の L1）と、段を下げる距離・描く距離（m）。
    constexpr std::string_view kLeafLitterTexturePath = "Textures/Vegetation/LeafLitterAtlas.png";
    constexpr float kLeafLitterLodDistance = 12.0f;
    /// @brief 切り株・枝・落ち葉の段を下げる距離（m）。
    constexpr float kSmallModelLodDistance = 15.0f;
    /// 木の影（T1。FW12 の型の影の印）: 影の絵に描く形を、本体より何段粗い LOD にするか（影の絵の重さを下げる。N の T1 の形 M の値）
    constexpr std::uint32_t kTreeShadowLodShift = 1;
    constexpr std::array<ValleyPlantKind, 3> kFloorKinds{ ValleyPlantKind::kAutumnFern, ValleyPlantKind::kForkedFern, ValleyPlantKind::kRoyalFern };
    /// @brief シダの株の段を下げる距離（m）。
    constexpr float kFernLodDistance = 15.0f;
    /// @brief 苔の塊の絵（地形の明るい苔の層と同じ絵。h2b-1）と、色の倍率と、描く距離（m）。
    constexpr std::string_view kMossColorPath = "Textures/Terrain/MossBright_Color.jpg";
    constexpr std::string_view kMossNormalPath = "Textures/Terrain/MossBright_Normal.jpg";
    constexpr float kMossMaxDistance = 80.0f;
    /// @brief 針葉樹の幼木と張り根のモデル（ほかの AI が作った物。モデルの見直し 6 回目）。
    constexpr std::array<std::string_view, ValleyForest::kSeedlingVariantCount> kSeedlingModelPaths{ "Models/Forest/ConiferSapling/ConiferSapling_01",
        "Models/Forest/ConiferSapling/ConiferSapling_02", "Models/Forest/ConiferSapling/ConiferSapling_03", "Models/Forest/ConiferSapling/ConiferSapling_04",
        "Models/Forest/ConiferSapling/ConiferSapling_05" };
    constexpr std::array<std::string_view, ValleyForest::kRootVariantCount> kRootModelPaths{ "Models/Forest/ExposedRoot/ExposedRoot_01",
        "Models/Forest/ExposedRoot/ExposedRoot_02", "Models/Forest/ExposedRoot/ExposedRoot_03", "Models/Forest/ExposedRoot/ExposedRoot_04" };
    /// @brief 写真のモデルを軽くした物（ffish.asia / floraZia.com の CC0。軽い段は無い。森の彩り）と、描く距離（m）。
    constexpr std::array<std::string_view, ValleyForest::kMushroomVariantCount> kMushroomModelPaths{ "Models/Forest/Mushroom/Mushroom_01.glb",
        "Models/Forest/Mushroom/Mushroom_02.glb", "Models/Forest/Mushroom/MushroomBrown_01.glb" }; // 3 つ目は第四弾の Mushroom_02（名前を替えて入れた。m5）
    /// @brief 第四弾のモデル（ほかの AI が作った物。軽い段つき。plan_wave04_models.md）。
    constexpr std::array<std::string_view, ValleyForest::kShrubModelVariantCount> kShrubModelPaths{ "Models/Forest/Shrub/Shrub_01", "Models/Forest/Shrub/Shrub_02",
        "Models/Forest/Shrub/Shrub_03", "Models/Forest/Shrub/Shrub_04" };
    constexpr std::array<std::string_view, ValleyForest::kFernModelVariantCount> kFernModelPaths{ "Models/Forest/Fern/FernClump_04", "Models/Forest/Fern/FernClump_05" };
    constexpr std::array<std::string_view, ValleyForest::kRiparianVariantCount> kRiparianModelPaths{ "Models/Forest/RiparianPlant/RiparianPlant_01",
        "Models/Forest/RiparianPlant/RiparianPlant_02", "Models/Forest/RiparianPlant/RiparianPlant_05" };
    constexpr std::array<std::string_view, 1> kClimberModelPaths{ "Models/Forest/TrunkClimber/TrunkClimber_01" };
    constexpr std::array<std::string_view, 1> kHangingMossModelPaths{ "Models/Forest/TrunkClimber/TrunkClimber_04" };
    /// @brief 第四弾のモデルの、描く距離（m）。
    constexpr float kRiparianMaxDistance = 45.0f;
    constexpr float kClimberMaxDistance = 70.0f;
    constexpr float kHangingMossMaxDistance = 50.0f;
    constexpr std::string_view kBracketModelPath = "Models/Forest/Mushroom/TurkeyTail_01.glb";
    constexpr std::string_view kNutModelPath = "Models/Forest/Nut/Chestnut_01.glb";
    constexpr float kMushroomMaxDistance = 30.0f;
    constexpr float kBracketMaxDistance = 40.0f;
    constexpr float kNutMaxDistance = 15.0f;
    /// @brief 針葉樹の幼木の段を下げる距離と描く距離（m。h2b-5）。
    constexpr float kSeedlingLodDistance = 10.0f;
    constexpr float kSeedlingMaxDistance = 60.0f;
    /// @brief 張り根の段を下げる距離と描く距離（m）。
    constexpr float kRootLodDistance = 30.0f;
    constexpr float kRootMaxDistance = 150.0f;
    /// @brief 木の段を下げる距離と描く距離（m。h2-10）。
    constexpr std::array<float, 2> kTreeLodDistances{ 25.0f, 70.0f }; // h2-10 の 40・120 から、重さを 4 ms の内に戻すために近づけた（h2 の幹の直し）
    constexpr float kTreeMaxDistance = 900.0f;
    /// @brief 若木と低木の段を下げる距離と描く距離（m。小さいので木より近くで消す）。
    constexpr std::array<float, 2> kSmallLodDistances{ 20.0f, 60.0f };
    constexpr float kSmallMaxDistance = 150.0f;
    /// @brief 目線の高さの葉の木の段を下げる距離と描く距離（m。h2b-12）。
    constexpr std::array<float, 2> kUnderstoryLodDistances{ 20.0f, 60.0f };
    constexpr float kUnderstoryMaxDistance = 300.0f;
    /// @brief シダと苔の描く距離（m。段は 1 つ。h2-10）。
    constexpr float kFloorMaxDistance = 60.0f;
    /// @brief 葉の色の倍率（絵の色に掛ける）。
    constexpr Engine::Vector4 kBroadleafLeafColor(0.62f, 0.78f, 0.55f, 1.0f);
    /// @brief 紅葉の葉の色の倍率（黄・橙・赤。初秋の色づき始め。l4）。
    constexpr Engine::Vector4 kAutumnYellowLeafColor(1.05f, 0.88f, 0.34f, 1.0f);
    constexpr Engine::Vector4 kAutumnOrangeLeafColor(1.10f, 0.62f, 0.24f, 1.0f);
    constexpr Engine::Vector4 kAutumnRedLeafColor(0.95f, 0.34f, 0.18f, 1.0f);
    constexpr Engine::Vector4 kSugiLeafColor(0.42f, 0.56f, 0.40f, 1.0f);
    constexpr Engine::Vector4 kShrubLeafColor(0.55f, 0.72f, 0.45f, 1.0f);
    /// @brief 切り株と立ち枯れと枝と落ち葉の描く距離（m）。
    constexpr float kStumpMaxDistance = 120.0f;
    constexpr float kBranchMaxDistance = 35.0f;
    constexpr float kLitterMaxDistance = 30.0f;
    /// @brief 樹皮に混ぜる苔の色（h2b-4）。
    constexpr Engine::Vector3 kBarkMossColor(0.22f, 0.32f, 0.11f);
    /// @brief 林床の岩の絵（地形の岩肌の層と同じ絵。h2b-6）、三平面の絵 1 枚の大きさ（m）、段の距離と描く距離（m）。
    constexpr std::string_view kRockColorPath = "Textures/Terrain/RockFace_Color.jpg";
    constexpr std::string_view kRockNormalPath = "Textures/Terrain/RockFace_Normal.jpg";
    constexpr std::string_view kRockSurfacePath = "Textures/Terrain/RockFace_Surface.jpg";
    constexpr float kRockTileSize = 1.5f;
    constexpr std::array<float, 2> kRockLodDistances{ 20.0f, 60.0f };
    constexpr float kRockMaxDistance = 300.0f;
    /// @brief 赤紫の岩と、濡れた岩の色の倍率（g5-5・g5-2）。
    constexpr Engine::Vector4 kReddishRockColor(0.95f, 0.74f, 0.76f, 1.0f);
    constexpr Engine::Vector4 kWetRockColor(0.55f, 0.55f, 0.55f, 1.0f);
    /// @brief 倒木の上向きの面の色の倍率（樹皮の絵を苔の緑に寄せる。h2-8）。
    /// @brief 色のむらの強さ（−1〜1 に掛ける）。
    constexpr float kColorVariationStrength = 0.6f;

    /// @brief 決まった乱数（0〜1。風の位相）。
    [[nodiscard]] float Hash01(std::uint32_t a, std::uint32_t b) {
        std::uint32_t h = a * 0x8DA6B343u ^ b * 0xD8163841u;
        h ^= h >> 13;
        h *= 0x85EBCA6Bu;
        h ^= h >> 16;
        return static_cast<float>(h & 0xFFFFFFu) / 16777215.0f;
    }

    /// @brief 置いた物を、草木の 1 本にする。
    [[nodiscard]] std::vector<Engine::VegetationInstance> ToInstances(const std::vector<ValleyPlant>& plants, std::uint32_t salt) {
        std::vector<Engine::VegetationInstance> instances;
        instances.reserve(plants.size());
        for (std::size_t i = 0; i < plants.size(); ++i) {
            const ValleyPlant& plant = plants[i];
            Engine::VegetationInstance instance;
            instance.m_position = Engine::Vector3(plant.m_x, plant.m_y, plant.m_z);
            instance.m_yaw = plant.m_yaw;
            instance.m_scale = plant.m_scale;
            instance.m_age = 1.0f;
            const float lean = std::sin(plant.m_leanAngle);
            instance.m_burnAndTilt = Engine::PackVegetationInstanceBurnAndTilt({ 0.0f, Engine::Vector3(plant.m_leanX * lean, std::cos(plant.m_leanAngle), plant.m_leanZ * lean) });
            instance.m_packed = Engine::PackVegetationInstanceExtras(
                { plant.m_variant, (plant.m_colorVariation * 2.0f - 1.0f) * kColorVariationStrength, Hash01(static_cast<std::uint32_t>(i), salt), 0 });
            instances.push_back(instance);
        }
        return instances;
    }

    /// @brief 型を 1 つ足して、置いた物を渡す。
    void AddType(Engine::VegetationComponent& plants, const std::vector<std::array<std::shared_ptr<Engine::Mesh>, ValleyTreeMeshes::kLodCount>>& variants, std::uint32_t lodCount,
        const std::array<float, 2>& lodDistances, float maxDistance, std::shared_ptr<Engine::Material> material, const std::vector<ValleyPlant>& source, std::uint32_t salt,
        bool shouldCastShadows = false) {
        if (source.empty()) {
            return;
        }
        Engine::VegetationMeshTypeDesc desc;
        for (const auto& lods : variants) {
            Engine::VegetationMeshVariant& variant = desc.m_variants.emplace_back();
            for (std::uint32_t lod = 0; lod < lodCount; ++lod) {
                variant.m_lodMeshes[lod] = lods[lod];
            }
        }
        desc.m_lodCount = lodCount;
        desc.m_lodDistances[0] = lodDistances[0];
        desc.m_lodDistances[1] = lodDistances[1];
        desc.m_lodDistances[2] = lodDistances[1] + 1.0f;
        desc.m_maxDistance = maxDistance;
        desc.m_material = std::move(material);
        desc.m_shouldCastShadows = shouldCastShadows;
        desc.m_shadowLodShift = shouldCastShadows ? kTreeShadowLodShift : 0u;
        if (const std::optional<std::uint32_t> type = plants.AddMeshType(desc)) {
            const std::vector<Engine::VegetationInstance> instances = ToInstances(source, salt);
            plants.SetInstances(*type, instances);
        }
    }
} // namespace

std::vector<Engine::AssetRequest> ValleyForestScene::CollectPreloadRequests() {
    std::vector<Engine::AssetRequest> requests;
    requests.push_back({ .m_kind = Engine::AssetRequestKind::Texture, .m_path = std::filesystem::path(kLeafTexturePath) });
    requests.push_back({ .m_kind = Engine::AssetRequestKind::Texture, .m_path = std::filesystem::path(kLeafLitterTexturePath) });
    for (const std::string_view path : kFloorModelPaths) {
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Model, .m_path = std::filesystem::path(path) });
    }
    for (const std::string_view path : kFloorModelLodPaths) {
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Model, .m_path = std::filesystem::path(path) });
    }
    for (const auto& paths : { kMossModelPaths, kMossModelLodPaths }) {
        for (const std::string_view path : paths) {
            requests.push_back({ .m_kind = Engine::AssetRequestKind::Model, .m_path = std::filesystem::path(path) });
        }
    }
    for (const std::string_view path : kLogModelPaths) {
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Model, .m_path = std::filesystem::path(path) });
    }
    for (const std::string_view path : kMushroomModelPaths) {
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Model, .m_path = std::filesystem::path(path) });
    }
    for (const std::string_view path : { kBracketModelPath, kNutModelPath }) {
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Model, .m_path = std::filesystem::path(path) });
    }
    for (const auto& names : { std::span<const std::string_view>(kStumpModelPaths), std::span<const std::string_view>(kSnagModelPaths),
             std::span<const std::string_view>(kBranchModelPaths),
             std::span<const std::string_view>(kSeedlingModelPaths), std::span<const std::string_view>(kRootModelPaths),
             std::span<const std::string_view>(kShrubModelPaths), std::span<const std::string_view>(kFernModelPaths),
             std::span<const std::string_view>(kRiparianModelPaths), std::span<const std::string_view>(kClimberModelPaths),
             std::span<const std::string_view>(kHangingMossModelPaths) }) {
        for (const std::string_view name : names) {
            requests.push_back({ .m_kind = Engine::AssetRequestKind::Model, .m_path = std::filesystem::path(std::string(name) + ".glb") });
            requests.push_back({ .m_kind = Engine::AssetRequestKind::Model, .m_path = std::filesystem::path(std::string(name) + "_LOD1.glb") });
        }
    }
    return requests;
}

void ValleyForestScene::Place(Engine::Scene& scene, const ValleyTerrain& valley, const std::shared_ptr<Engine::Shader>& shader) {
    if (!valley.m_forestMeshes.has_value()) {
        return;
    }
    const ValleyForestMeshes& meshes = *valley.m_forestMeshes;
    const ValleyForest& forest = valley.m_forest;
    Engine::AssetManager& assets = scene.GetServices().GetAssetManager();
    // 苔の絵（N の岩肌 R2 の苔。上向きの面に混ぜる。h2b-4）
    const std::shared_ptr<Engine::Texture> mossTexture = assets.LoadTexture(std::filesystem::path(kMossColorPath), Engine::TextureColorSpace::Color);
    const auto makeMoss = [&mossTexture](float amount, float upStart, float upFull) {
        Engine::MaterialMossSettings moss;
        moss.m_amount = amount;
        moss.m_color = kBarkMossColor;
        moss.m_upStart = upStart;
        moss.m_upFull = upFull;
        moss.m_noiseScale = 0.6f;
        moss.m_noiseStrength = 0.7f;
        return moss;
    };
    const auto makeBark = [&shader, &meshes, &mossTexture](const Engine::Vector4& color) {
        auto material = std::make_shared<Engine::Material>(shader, color);
        material->SetMetallic(0.0f);
        material->SetRoughness(1.0f);
        material->SetBaseColorTexture(meshes.m_bark.m_baseColor);
        material->SetNormalTexture(meshes.m_bark.m_normal);
        material->SetMetallicRoughnessTexture(meshes.m_bark.m_surface); // 金属の値が 0 なので、B（高さ）は効かない
        material->SetOcclusionTexture(meshes.m_bark.m_surface);
        material->SetMossTexture(mossTexture);
        return material;
    };
    // 苔の付いた樹皮（広葉樹の根元の張りと枝の上、倒木と切り株の上。h2b-4）
    const auto makeMossyBark = [&makeBark, &makeMoss](const Engine::Vector4& color, float amount, float upStart, float upFull) {
        std::shared_ptr<Engine::Material> material = makeBark(color);
        material->SetMoss(makeMoss(amount, upStart, upFull));
        return material;
    };
    const std::shared_ptr<Engine::Texture> leafTexture = assets.LoadTexture(std::filesystem::path(kLeafTexturePath));
    const auto makeLeaves = [&shader, &leafTexture](const Engine::Vector4& color) {
        auto material = std::make_shared<Engine::Material>(shader, color);
        material->SetMetallic(0.0f);
        material->SetRoughness(0.75f);
        material->SetBaseColorTexture(leafTexture);
        material->SetAlphaMode(Engine::AlphaMode::Cutout);
        material->SetDoubleSided(true);
        return material;
    };
    const Engine::Vector4 white(1.0f, 1.0f, 1.0f, 1.0f);

    // 木・若木・低木（樹皮と葉は同じ置き場所の 2 つの型）
    // 木の影（T1）: 木・若木・低木・下の木の型だけ影を落とす。レイの影の使えない GPU では立てない（影の絵の道で、光の影の距離まで草木を描くと重いため。
    // FW12 の EngineServices::IsRayQuerySupported）。立ち枯れ・切り株・倒木・根・岩・床の草は影に入れない
    const bool treesCastShadows = scene.GetServices().IsRayQuerySupported();
    Engine::GameObject& forestObject = scene.CreateObject("Forest");
    Engine::VegetationComponent& plants = forestObject.AddComponent<Engine::VegetationComponent>();
    const std::uint32_t lods = ValleyTreeMeshes::kLodCount;
    const std::vector<ValleyPlant>& broadleaf = forest.Get(ValleyPlantKind::kBroadleaf);
    const std::vector<ValleyPlant>& sugi = forest.Get(ValleyPlantKind::kSugi);
    const std::vector<ValleyPlant>& saplings = forest.Get(ValleyPlantKind::kSapling);
    const std::vector<ValleyPlant>& shrubs = forest.Get(ValleyPlantKind::kShrub);
    AddType(plants, meshes.m_broadleaf.m_bark, lods, kTreeLodDistances, kTreeMaxDistance, makeMossyBark(white, 0.8f, 0.05f, 0.55f), broadleaf, 1u, treesCastShadows);
    // 葉は、紅葉の色づき（緑・黄・橙・赤）ごとに型を分ける（樹皮と同じ種 1 で、風の揺れの位相をそろえる。plan_life.md の l4）
    {
        std::array<std::vector<ValleyPlant>, 4> tinted;
        for (const ValleyPlant& plant : broadleaf) {
            tinted[ValleyForest::ComputeAutumnTint(plant)].push_back(plant);
        }
        const std::array<Engine::Vector4, 4> colors{ kBroadleafLeafColor, kAutumnYellowLeafColor, kAutumnOrangeLeafColor, kAutumnRedLeafColor };
        for (std::size_t i = 0; i < tinted.size(); ++i) {
            AddType(plants, meshes.m_broadleaf.m_leaves, lods, kTreeLodDistances, kTreeMaxDistance, makeLeaves(colors[i]), tinted[i], 1u, treesCastShadows);
        }
    }
    AddType(plants, meshes.m_sugi.m_bark, lods, kTreeLodDistances, kTreeMaxDistance, makeBark(white), sugi, 2u, treesCastShadows);
    AddType(plants, meshes.m_sugi.m_leaves, lods, kTreeLodDistances, kTreeMaxDistance, makeLeaves(kSugiLeafColor), sugi, 2u, treesCastShadows);
    AddType(plants, meshes.m_broadleaf.m_bark, lods, kSmallLodDistances, kSmallMaxDistance, makeBark(white), saplings, 3u, treesCastShadows);
    AddType(plants, meshes.m_broadleaf.m_leaves, lods, kSmallLodDistances, kSmallMaxDistance, makeLeaves(kBroadleafLeafColor), saplings, 3u, treesCastShadows);
    AddType(plants, meshes.m_shrub.m_bark, lods, kSmallLodDistances, kSmallMaxDistance, makeBark(white), shrubs, 4u, treesCastShadows);
    AddType(plants, meshes.m_shrub.m_leaves, lods, kSmallLodDistances, kSmallMaxDistance, makeLeaves(kShrubLeafColor), shrubs, 4u, treesCastShadows);
    // 目線の高さの葉の木（h2b-12）
    const std::vector<ValleyPlant>& understory = forest.Get(ValleyPlantKind::kUnderstory);
    AddType(plants, meshes.m_understory.m_bark, lods, kUnderstoryLodDistances, kUnderstoryMaxDistance, makeMossyBark(white, 0.6f, 0.1f, 0.6f), understory, 7u, treesCastShadows);
    AddType(plants, meshes.m_understory.m_leaves, lods, kUnderstoryLodDistances, kUnderstoryMaxDistance, makeLeaves(kBroadleafLeafColor), understory, 7u, treesCastShadows);

    // ほかの AI が作ったモデル（変種ごとに絵が違うので、変種ごとに型を分け、置いた物も変種で分ける。モデルの見直し 4 回目）
    std::uint32_t modelSalt = 40;
    Engine::VegetationComponent* target = &plants; // 型を足す草木の部品（1 つに 64 型まで。第四弾のモデルは 2 つ目に入れる）
    const auto addModelVariants = [&](std::span<const std::string> paths, std::span<const std::string> lodPaths, float lodDistance, float maxDistance,
                                      const std::vector<ValleyPlant>& source, bool isDoubleSided) {
        for (std::size_t i = 0; i < paths.size(); ++i) {
            Engine::Model model = assets.LoadModel(std::filesystem::path(paths[i]), shader);
            if (model.m_mesh == nullptr || model.m_materials.empty()) {
                continue; // Error は LoadModel が出してある
            }
            const Engine::Model lod = i < lodPaths.size() ? assets.LoadModel(std::filesystem::path(lodPaths[i]), shader) : Engine::Model{};
            const bool hasLod = lod.m_mesh != nullptr;
            std::shared_ptr<Engine::Material> material = std::move(model.m_materials[0]);
            if (isDoubleSided) {
                material->SetAlphaMode(Engine::AlphaMode::Cutout);
                material->SetDoubleSided(true);
            }
            std::vector<ValleyPlant> instances;
            for (const ValleyPlant& plant : source) {
                if (plant.m_variant == i) {
                    instances.push_back(plant);
                    instances.back().m_variant = 0;
                }
            }
            const std::vector<std::array<std::shared_ptr<Engine::Mesh>, ValleyTreeMeshes::kLodCount>> variants{ { model.m_mesh, hasLod ? lod.m_mesh : nullptr, nullptr } };
            AddType(*target, variants, hasLod ? 2u : 1u, { lodDistance, maxDistance }, maxDistance, std::move(material), instances, modelSalt++);
        }
    };
    const auto withSuffix = [](std::span<const std::string_view> names, std::string_view suffix) {
        std::vector<std::string> paths;
        for (const std::string_view name : names) {
            paths.push_back(std::string(name) + std::string(suffix));
        }
        return paths;
    };
    addModelVariants(withSuffix(kStumpModelPaths, ".glb"), withSuffix(kStumpModelPaths, "_LOD1.glb"), kSmallModelLodDistance, kStumpMaxDistance,
        forest.Get(ValleyPlantKind::kStump), false);
    addModelVariants(withSuffix(kSnagModelPaths, ".glb"), withSuffix(kSnagModelPaths, "_LOD1.glb"), kSmallModelLodDistance * 2.0f, kTreeMaxDistance,
        forest.Get(ValleyPlantKind::kSnag), false);
    addModelVariants(withSuffix(kBranchModelPaths, ".glb"), withSuffix(kBranchModelPaths, "_LOD1.glb"), kSmallModelLodDistance, kBranchMaxDistance,
        forest.Get(ValleyPlantKind::kBranch), false);
    // 落ち葉の散らばり（1 枚ずつの葉を積んだ手続きの網と、自作の葉の帳。切り抜き・両面。L1）
    {
        auto material = std::make_shared<Engine::Material>(shader, white);
        material->SetMetallic(0.0f);
        material->SetRoughness(0.85f);
        material->SetBaseColorTexture(assets.LoadTexture(std::filesystem::path(kLeafLitterTexturePath)));
        material->SetAlphaMode(Engine::AlphaMode::Cutout);
        material->SetDoubleSided(true);
        AddType(*target, meshes.m_leafLitter, 2u, { kLeafLitterLodDistance, kLitterMaxDistance }, kLitterMaxDistance, std::move(material), forest.Get(ValleyPlantKind::kLitter),
            modelSalt++);
    }
    addModelVariants(withSuffix(kSeedlingModelPaths, ".glb"), withSuffix(kSeedlingModelPaths, "_LOD1.glb"), kSeedlingLodDistance, kSeedlingMaxDistance,
        forest.Get(ValleyPlantKind::kSeedling), true);
    addModelVariants(withSuffix(kRootModelPaths, ".glb"), withSuffix(kRootModelPaths, "_LOD1.glb"), kRootLodDistance, kRootMaxDistance,
        forest.Get(ValleyPlantKind::kExposedRoot), false);
    // キノコ・カワラタケ・栗の実（写真のモデルを軽くした物。森の彩り）
    addModelVariants(std::vector<std::string>(kMushroomModelPaths.begin(), kMushroomModelPaths.end()), {}, kMushroomMaxDistance, kMushroomMaxDistance,
        forest.Get(ValleyPlantKind::kMushroom), false);
    addModelVariants(std::vector<std::string>{ std::string(kBracketModelPath) }, {}, kBracketMaxDistance, kBracketMaxDistance, forest.Get(ValleyPlantKind::kBracketFungus), false);
    addModelVariants(std::vector<std::string>{ std::string(kNutModelPath) }, {}, kNutMaxDistance, kNutMaxDistance, forest.Get(ValleyPlantKind::kNut), false);
    // 第四弾のモデル（plan_wave04_models.md）: 低木・シダ・水辺の草・幹のつると垂れる苔。葉は切り抜きで両面
    // 1 つの草木の部品の型は 64 までなので、2 つ目の部品（同じ場面の別の GameObject）に入れる
    Engine::GameObject& wave04Object = scene.CreateObject("ForestWave04");
    target = &wave04Object.AddComponent<Engine::VegetationComponent>();
    addModelVariants(withSuffix(kShrubModelPaths, ".glb"), withSuffix(kShrubModelPaths, "_LOD1.glb"), kSmallModelLodDistance, kSmallMaxDistance,
        forest.Get(ValleyPlantKind::kShrubModel), true);
    addModelVariants(withSuffix(kFernModelPaths, ".glb"), withSuffix(kFernModelPaths, "_LOD1.glb"), kFernLodDistance, kFloorMaxDistance,
        forest.Get(ValleyPlantKind::kFernModel), true);
    addModelVariants(withSuffix(kRiparianModelPaths, ".glb"), withSuffix(kRiparianModelPaths, "_LOD1.glb"), kFernLodDistance, kRiparianMaxDistance,
        forest.Get(ValleyPlantKind::kRiparian), true);
    addModelVariants(withSuffix(kClimberModelPaths, ".glb"), withSuffix(kClimberModelPaths, "_LOD1.glb"), kSmallModelLodDistance * 2.0f, kClimberMaxDistance,
        forest.Get(ValleyPlantKind::kTrunkClimber), true);
    addModelVariants(withSuffix(kHangingMossModelPaths, ".glb"), withSuffix(kHangingMossModelPaths, "_LOD1.glb"), kSmallModelLodDistance, kHangingMossMaxDistance,
        forest.Get(ValleyPlantKind::kHangingMoss), true);

    // 林床と斜面の岩（N の岩 R1 の形に、地形の岩肌の絵を三平面で貼り、上向きの面に苔。h2b-6）
    {
        auto material = std::make_shared<Engine::Material>(shader, white);
        material->SetMetallic(0.0f);
        material->SetRoughness(0.9f);
        material->SetBaseColorTexture(assets.LoadTexture(std::filesystem::path(kRockColorPath), Engine::TextureColorSpace::Color));
        material->SetNormalTexture(assets.LoadTexture(std::filesystem::path(kRockNormalPath), Engine::TextureColorSpace::Data));
        material->SetMetallicRoughnessTexture(assets.LoadTexture(std::filesystem::path(kRockSurfacePath), Engine::TextureColorSpace::Data));
        material->SetOcclusionTexture(assets.LoadTexture(std::filesystem::path(kRockSurfacePath), Engine::TextureColorSpace::Data));
        material->SetTriplanar(kRockTileSize);
        material->SetMossTexture(mossTexture);
        material->SetMoss(makeMoss(0.9f, 0.35f, 0.75f));
        AddType(plants, meshes.m_rocks, Engine::kRockLodCount, kRockLodDistances, kRockMaxDistance, std::move(material), forest.Get(ValleyPlantKind::kRock), 24u);
    }
    // N の岩を置く g5: 大岩と岩棚（乾いた岩）、赤紫、濡れた岩（暗く、つやがあり、苔は薄い）
    const auto makeRock = [&](const Engine::Vector4& color, float roughness, float mossAmount) {
        auto material = std::make_shared<Engine::Material>(shader, color);
        material->SetMetallic(0.0f);
        material->SetRoughness(roughness);
        material->SetBaseColorTexture(assets.LoadTexture(std::filesystem::path(kRockColorPath), Engine::TextureColorSpace::Color));
        material->SetNormalTexture(assets.LoadTexture(std::filesystem::path(kRockNormalPath), Engine::TextureColorSpace::Data));
        if (roughness >= 0.8f) {
            // 乾いた岩は、絵の粗さを使う（濡れた岩は、絵の粗さを使わず、値の粗さで、つやを出す）
            material->SetMetallicRoughnessTexture(assets.LoadTexture(std::filesystem::path(kRockSurfacePath), Engine::TextureColorSpace::Data));
        }
        material->SetOcclusionTexture(assets.LoadTexture(std::filesystem::path(kRockSurfacePath), Engine::TextureColorSpace::Data));
        material->SetTriplanar(kRockTileSize);
        material->SetMossTexture(mossTexture);
        material->SetMoss(makeMoss(mossAmount, 0.35f, 0.75f));
        return material;
    };
    AddType(plants, meshes.m_rocks, Engine::kRockLodCount, kRockLodDistances, kRockMaxDistance, makeRock(white, 0.9f, 0.9f), forest.Get(ValleyPlantKind::kBigRock), 26u);
    AddType(plants, meshes.m_rocks, Engine::kRockLodCount, kRockLodDistances, kRockMaxDistance, makeRock(kReddishRockColor, 0.9f, 0.6f),
        forest.Get(ValleyPlantKind::kBigRockReddish), 27u);
    AddType(plants, meshes.m_rocks, Engine::kRockLodCount, kRockLodDistances, kRockMaxDistance, makeRock(kWetRockColor, 0.35f, 0.3f), forest.Get(ValleyPlantKind::kWetRock), 28u);
    AddType(plants, meshes.m_rocks, Engine::kRockLodCount, kRockLodDistances, kRockMaxDistance,
        makeRock(Engine::Vector4(kWetRockColor.x * kReddishRockColor.x, kWetRockColor.y * kReddishRockColor.y, kWetRockColor.z * kReddishRockColor.z, 1.0f), 0.35f, 0.3f),
        forest.Get(ValleyPlantKind::kWetRockReddish), 29u);

    // 苔の塊（ほかの AI が作ったモデル。変種 6 つ、軽い段つき。変種ごとに絵が違うので、変種ごとの型にする）
    {
        std::vector<std::string> paths(kMossModelPaths.begin(), kMossModelPaths.end());
        std::vector<std::string> lodPaths(kMossModelLodPaths.begin(), kMossModelLodPaths.end());
        addModelVariants(paths, lodPaths, kMossLodDistance, kMossMaxDistance, forest.Get(ValleyPlantKind::kMoss), true);
    }

    // シダと苔（モデルの形と材質をそのまま使う。読めなかったモデルは置かない）
    for (std::size_t i = 0; i < kFloorModelPaths.size(); ++i) {
        Engine::Model model = assets.LoadModel(std::filesystem::path(kFloorModelPaths[i]), shader);
        if (model.m_mesh == nullptr || model.m_materials.empty()) {
            continue; // Error は LoadModel が出してある
        }
        // 軽い段（読めなければ、段 1 つで描く）
        const Engine::Model lod = assets.LoadModel(std::filesystem::path(kFloorModelLodPaths[i]), shader);
        const bool hasLod = lod.m_mesh != nullptr;
        std::shared_ptr<Engine::Material> material = std::move(model.m_materials[0]);
        material->SetAlphaMode(Engine::AlphaMode::Cutout);
        material->SetDoubleSided(true);
        const std::vector<std::array<std::shared_ptr<Engine::Mesh>, ValleyTreeMeshes::kLodCount>> variants{ { model.m_mesh, hasLod ? lod.m_mesh : nullptr, nullptr } };
        AddType(plants, variants, hasLod ? 2u : 1u, { kFernLodDistance, kFloorMaxDistance }, kFloorMaxDistance, std::move(material), forest.Get(kFloorKinds[i]),
            10u + static_cast<std::uint32_t>(i));
    }

    // 倒木（ほかの AI が作ったモデルの形と絵をそのまま使う。モデルは長さが X の向きなので、置いた物の向きから 90° 回す。坂に沿わせて傾ける）
    {
        std::vector<ValleyPlant> logs;
        for (const ValleyLog& log : forest.m_logs) {
            ValleyPlant plant;
            plant.m_x = log.m_x;
            plant.m_y = log.m_y;
            plant.m_z = log.m_z;
            plant.m_yaw = log.m_yaw - 0.5f * 3.14159265f;
            plant.m_scale = log.m_scale;
            plant.m_variant = log.m_variant;
            // 上向きの軸を、長さの向きへ傾き（m_pitch）の分だけ倒す（+向きの端が上がるとき、上の軸は −向きへ倒れる）
            plant.m_leanX = -std::sin(log.m_yaw);
            plant.m_leanZ = -std::cos(log.m_yaw);
            plant.m_leanAngle = log.m_pitch;
            logs.push_back(plant);
        }
        std::vector<std::string> paths(kLogModelPaths.begin(), kLogModelPaths.end());
        addModelVariants(paths, {}, kLogMaxDistance, kLogMaxDistance, logs, false);
    }
}

std::vector<WalkObstacle> ValleyForestScene::ComputeObstacles(const ValleyTerrain& valley) {
    if (valley.m_data == nullptr) {
        return {};
    }
    return valley.m_forest.ComputeObstacles(*valley.m_data);
}
