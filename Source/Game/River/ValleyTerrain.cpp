#include "Game/River/ValleyTerrain.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/Terrain/TerrainHeightField.h"
#include "Engine/Graphics/Terrain/TerrainLayers.h"
#include "Engine/Graphics/Terrain/TerrainMeshSet.h"
#include "Engine/Graphics/Terrain/TerrainSurfaceMaps.h"
#include "Engine/Graphics/Terrain/TerrainTexelMap.h"
#include "Engine/Graphics/Terrain/TerrainValueLayer.h"
#include "Game/River/RiverFlowField.h"
#include "Game/River/ValleyNoise.h"
#include "Game/Camp/CampLayout.h"
#include "Engine/Utility/Math/ColorSpace.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/Components/TerrainComponent.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace {
    /// @brief 水のかかる塊の段の上限（細い渓流と段の形が崩れないように、一番細かい段だけにする。渓流への作り直しの g2-9）。
    constexpr std::uint8_t kWaterChunkMaxLod = 0;
    /// @brief 川原の小石にする、水際からの距離（m。景色の段の s1-3。渓流への作り直しの g2-6 で 2.5 から細くした）。
    constexpr float kPebbleShoreWidth = 1.2f;
    /// @brief 土と濃い苔を混ぜる、水際からの距離（m。s1-3。g2-6 で 6 から細くした）。
    constexpr float kBankShoreWidth = 4.0f;
    /// @brief 切り立った岸を苔むした岩にする、水際からの距離（m）と、傾き（法線の y。25° は 0.906）の始まりと全部（g2-6）。
    constexpr float kSteepBankWidth = 4.0f;
    constexpr float kSteepBankSlopeStart = 0.93f;
    constexpr float kSteepBankSlopeFull = 0.88f;
    /// @brief 苔むした岩にし始める法線の y と、それだけになる y（s1-3）。
    constexpr float kMossyRockSlopeStart = 0.9f;
    constexpr float kMossyRockSlopeFull = 0.8f;
    /// @brief 岩肌にし始める法線の y と、それだけになる y（s1-3。これより急な所は岩肌）。
    constexpr float kRockFaceSlopeStart = 0.76f;
    constexpr float kRockFaceSlopeFull = 0.68f;
    /// @brief 平らな所の苔の島と土の模様のノイズの大きさ（m。森の置き方と同じ値を ValleyNoise に置く）。
    constexpr float kMossNoiseScale = ValleyNoise::kMossScale;
    constexpr float kDetailNoiseScale = ValleyNoise::kDetailScale;

    /// @brief 層の並び（重みの絵 1 枚目が 0〜3、2 枚目が 4〜7。s1-1）。
    enum GroundLayer : std::size_t {
        kForestFloor = 0, ///< 森の床（落ち葉と土）
        kSoil = 1,        ///< 土
        kPebbles = 2,     ///< 川原の小石
        kMossBright = 3,  ///< 明るい苔
        kHaze = 4,        ///< 遠くの霞（s0-8。色だけ）
        kMossDeep = 5,    ///< 濃い苔の絨毯
        kRockFace = 6,    ///< 岩肌（崖は三平面）
        kMossyRock = 7,   ///< 苔むした岩
        kGroundLayerCount = 8,
    };

    /// @brief 層の決まり（絵のある層は、ValleyGroundTextures の何番目の絵か。絵が無ければ m_fallbackColor で描く）。
    struct GroundLayerRule final {
        int m_textureIndex = -1;         ///< ValleyGroundTextures の番号（-1 なら絵を使わない）
        Engine::Vector3 m_fallbackColor; ///< 絵が無いときの色
        float m_tileSize = 4.0f;         ///< 絵 1 枚ぶんの大きさ（m。s1-4）
        float m_heightBlend = 0.4f;      ///< 高さの混ぜ（s1-5）
        bool m_isTriplanar = false;      ///< 三平面で貼るか（急な斜面で絵が縦に伸びないように。岩肌・苔むした岩・濃い苔・森の床。渓流への作り直しの h1）
        Engine::Vector3 m_textureTint = Engine::Vector3(1.0f, 1.0f, 1.0f); ///< 絵に掛ける色の倍率
    };
    constexpr std::array<GroundLayerRule, kGroundLayerCount> kGroundLayers{ {
        { 0, Engine::Vector3(0.22f, 0.20f, 0.13f), 3.0f, 0.4f, true, Engine::Vector3(0.52f, 0.50f, 0.36f) }, // 森の床（白っぽさを消し、暗く緑寄りにする。h2b-1）
        { 1, Engine::Vector3(0.36f, 0.28f, 0.19f), 3.0f, 0.4f, false },  // 土
        { 2, Engine::Vector3(0.52f, 0.49f, 0.43f), 1.5f, 0.6f, false },  // 川原の小石
        { 3, Engine::Vector3(0.25f, 0.36f, 0.12f), 2.5f, 0.4f, false },  // 明るい苔
        { -1, Engine::Vector3(0.50f, 0.56f, 0.60f), 4.0f, 0.0f, false }, // 遠くの霞
        { 4, Engine::Vector3(0.14f, 0.24f, 0.09f), 2.5f, 0.4f, true },   // 濃い苔
        { 5, Engine::Vector3(0.36f, 0.36f, 0.33f), 6.0f, 0.4f, true },   // 岩肌（Rock 020 の灰色の岩。s1 の直し ①）
        { 6, Engine::Vector3(0.30f, 0.34f, 0.24f), 4.0f, 0.6f, true },   // 苔むした岩
    } };

    /// @brief 層の写真の絵の名前（Assets/Textures/Terrain/<名前>_Color.jpg など。ValleyGroundTextures の順）。
    constexpr std::array<const char*, ValleyGroundTextures::kLayerCount> kGroundTextureNames{ "ForestFloor", "Soil", "Pebbles", "MossBright", "MossDeep", "RockFace", "MossyRock" };
    /// @brief 層の写真の絵のフォルダ（Assets からの相対パス）。
    constexpr const char* kGroundTextureDirectory = "Textures/Terrain/";
    /// @brief 遠くの霞の仮の形（景色の段の s0-8。W の霞が main に入るまで）: 歩ける範囲からの距離（m）で、地形の色を空に近い色へ寄せる。
    ///        見る向きでは変わらない、塗り分けの色だけの仮の形。
    constexpr float kHazeStartDistance = 25.0f;
    constexpr float kHazeFullDistance = 110.0f;
    constexpr float kHazeMaxWeight = 0.2f; // 森の下の地面が白く見えないよう、0.55 から下げた（h2b-1。霞は W の霞のパスに任せる）
    /// @brief 幹の近くの落ち葉（L3）: 幹（広葉樹と杉）から kTrunkLitterNear まで一番強く、kTrunkLitterFar で 0。そこでは苔の層を kTrunkMossCut の割合まで減らし、
    ///        森の床（落ち葉の写真）にする。窪み（kHollowSpan 離れた 4 点の平均より低い所）は苔にする（湿った所。手の確かめの指摘 5〜7）。
    constexpr float kTrunkLitterNear = 1.5f;
    constexpr float kTrunkLitterFar = 7.0f;
    constexpr float kTrunkMossCut = 0.85f;
    constexpr float kHollowSpan = 1.5f;
    constexpr float kHollowStart = 0.03f;
    constexpr float kHollowFull = 0.12f;

    /// @brief 点ごとの「幹の近さ」（0〜1。森の幹の周りに判を押す）。
    [[nodiscard]] std::vector<float> ComputeTrunkNearness(const ValleyForest& forest) {
        std::vector<float> nearness(ValleyData::GetSampleCount(), 0.0f);
        for (const ValleyPlantKind kind : { ValleyPlantKind::kBroadleaf, ValleyPlantKind::kSugi }) {
            for (const ValleyPlant& tree : forest.Get(kind)) {
                const auto x0 = static_cast<std::int32_t>(std::floor((tree.m_x - kTrunkLitterFar) / ValleyData::kCellSize));
                const auto x1 = static_cast<std::int32_t>(std::ceil((tree.m_x + kTrunkLitterFar) / ValleyData::kCellSize));
                const auto z0 = static_cast<std::int32_t>(std::floor((tree.m_z - kTrunkLitterFar) / ValleyData::kCellSize));
                const auto z1 = static_cast<std::int32_t>(std::ceil((tree.m_z + kTrunkLitterFar) / ValleyData::kCellSize));
                for (std::int32_t z = std::max(z0, 0); z <= std::min(z1, static_cast<std::int32_t>(ValleyData::kSampleCountZ) - 1); ++z) {
                    for (std::int32_t x = std::max(x0, 0); x <= std::min(x1, static_cast<std::int32_t>(ValleyData::kSampleCountX) - 1); ++x) {
                        const float distance = std::hypot(static_cast<float>(x) * ValleyData::kCellSize - tree.m_x, static_cast<float>(z) * ValleyData::kCellSize - tree.m_z);
                        const float t = std::clamp((distance - kTrunkLitterNear) / (kTrunkLitterFar - kTrunkLitterNear), 0.0f, 1.0f);
                        const float value = 1.0f - t * t * (3.0f - 2.0f * t);
                        float& cell = nearness[static_cast<std::size_t>(z) * ValleyData::kSampleCountX + static_cast<std::size_t>(x)];
                        cell = std::max(cell, value);
                    }
                }
            }
        }
        return nearness;
    }

    /// @brief 層を使えないときの地形の色と、粗さ。
    constexpr Engine::Vector4 kTerrainColor(0.24f, 0.34f, 0.15f, 1.0f);
    constexpr float kTerrainRoughness = 0.95f;

    /// @brief a から b の間で 0 から 1 へなめらかに変わる値（a > b でもよい）。
    [[nodiscard]] float SmoothStep(float a, float b, float value) {
        const float t = std::clamp((value - a) / (b - a), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    /// @brief 傾きと水際までの距離とノイズで、層の重みを塗る（景色の段の s1-3）。
    [[nodiscard]] bool PaintSurface(Engine::TerrainSurfaceMaps& maps, const Engine::TerrainHeightField& field, const std::vector<float>& shoreDistances,
        const std::vector<float>& walkDistances, const std::vector<float>& trailDistances, const std::vector<float>& trunkNearness) {
        const std::uint32_t width = maps.GetWidth();
        const std::uint32_t height = maps.GetHeight();
        const std::uint32_t sampleCountX = field.GetSampleCountX();
        const float cellSize = field.GetCellSize();
        std::vector<Engine::TerrainTexel> weights(static_cast<std::size_t>(width) * height);
        std::vector<Engine::TerrainTexel> hazeWeights(static_cast<std::size_t>(width) * height);
        for (std::uint32_t cellZ = 0; cellZ < height; ++cellZ) {
            for (std::uint32_t cellX = 0; cellX < width; ++cellX) {
                const float x = (static_cast<float>(cellX) + 0.5f) * cellSize;
                const float z = (static_cast<float>(cellZ) + 0.5f) * cellSize;
                const Engine::Vector3 normal = field.TryGetNormal(x, z).value_or(Engine::Vector3::Up());
                const std::size_t corner = static_cast<std::size_t>(cellZ) * sampleCountX + cellX;
                const float shore = 0.25f * (shoreDistances[corner] + shoreDistances[corner + 1] + shoreDistances[corner + sampleCountX] + shoreDistances[corner + sampleCountX + 1]);
                const float walk = 0.25f * (walkDistances[corner] + walkDistances[corner + 1] + walkDistances[corner + sampleCountX] + walkDistances[corner + sampleCountX + 1]);
                const float trail = trailDistances.size() == shoreDistances.size()
                    ? std::min({ trailDistances[corner], trailDistances[corner + 1], trailDistances[corner + sampleCountX], trailDistances[corner + sampleCountX + 1] })
                    : ValleyTrails::kMaxDistance;
                const float trunk = trunkNearness.size() == shoreDistances.size()
                    ? 0.25f * (trunkNearness[corner] + trunkNearness[corner + 1] + trunkNearness[corner + sampleCountX] + trunkNearness[corner + sampleCountX + 1])
                    : 0.0f;
                const float here = field.TryGetHeight(x, z).value_or(0.0f);
                const auto heightAt = [&field, here](float px, float pz) { return field.TryGetHeight(px, pz).value_or(here); };
                const float around = 0.25f * (heightAt(x + kHollowSpan, z) + heightAt(x - kHollowSpan, z) + heightAt(x, z + kHollowSpan) + heightAt(x, z - kHollowSpan));
                const float hollow = SmoothStep(kHollowStart, kHollowFull, around - here);
                const float mossNoise = ValleyNoise::ValueNoise(x, z, kMossNoiseScale, ValleyNoise::kMossSeed);
                const float detailNoise = ValleyNoise::ValueNoise(x, z, kDetailNoiseScale, ValleyNoise::kDetailSeed);
                std::array<float, kGroundLayerCount> layer{};
                // 遠くの霞（s0-8）→ 水際の川原の小石 → 急な所の岩肌 → 中くらいの傾きの苔むした岩 → 岸の土と濃い苔 → 平らな所の苔の島と土 → 残りは森の床
                layer[kHaze] = SmoothStep(kHazeStartDistance, kHazeFullDistance, walk) * kHazeMaxWeight;
                float remaining = 1.0f - layer[kHaze];
                const auto take = [&remaining](float amount) {
                    const float weight = std::clamp(amount, 0.0f, 1.0f) * remaining;
                    remaining -= weight;
                    return weight;
                };
                layer[kPebbles] = take(1.0f - SmoothStep(0.0f, kPebbleShoreWidth, shore));
                layer[kRockFace] = take(SmoothStep(kRockFaceSlopeStart, kRockFaceSlopeFull, normal.y));
                layer[kMossyRock] = take(SmoothStep(kMossyRockSlopeStart, kMossyRockSlopeFull, normal.y));
                // 水際の切り立った岸は、苔むした岩（g2-6）
                layer[kMossyRock] += take((1.0f - SmoothStep(kPebbleShoreWidth, kSteepBankWidth, shore)) * SmoothStep(kSteepBankSlopeStart, kSteepBankSlopeFull, normal.y));
                // 獣道は踏まれた土（h2b-7。道の幅の外 0.5 m でなじませる）
                layer[kSoil] += take(0.9f * (1.0f - SmoothStep(ValleyTrails::kHalfWidth * 0.6f, ValleyTrails::kHalfWidth + 0.5f, trail)));
                const float bank = take(1.0f - SmoothStep(kPebbleShoreWidth, kBankShoreWidth, shore));
                layer[kSoil] += bank * detailNoise;
                layer[kMossDeep] += bank * (1.0f - detailNoise);
                // 平らな所の半分ほどが苔（h2b-1 で 30〜40% から広げた。推測）。幹の近くは落ち葉にするので減らし、窪みは苔にする（L3）
                const float moss = take(std::max(SmoothStep(0.35f, 0.55f, mossNoise) * (1.0f - kTrunkMossCut * trunk), hollow));
                const float deepShare = SmoothStep(0.4f, 0.6f, detailNoise);
                layer[kMossDeep] += moss * deepShare;
                layer[kMossBright] += moss * (1.0f - deepShare);
                layer[kSoil] += take(SmoothStep(0.72f, 0.82f, detailNoise)); // 土は 10% ほど
                layer[kForestFloor] += remaining;
                const auto toByte = [](float weight) { return static_cast<std::uint8_t>(std::lround(std::clamp(weight, 0.0f, 1.0f) * 255.0f)); };
                const std::size_t index = static_cast<std::size_t>(cellZ) * width + cellX;
                weights[index] = { toByte(layer[0]), toByte(layer[1]), toByte(layer[2]), toByte(layer[3]) };
                hazeWeights[index] = { toByte(layer[4]), toByte(layer[5]), toByte(layer[6]), toByte(layer[7]) };
            }
        }
        const Engine::TerrainTexelRect rect{ 0, 0, width, height };
        return maps.GetWeightMap(0).Write(rect, weights) && maps.GetWeightMap(1).Write(rect, hazeWeights);
    }

    /// @brief 点ごとの、歩ける範囲までの距離（m。ComputeValleyShoreDistances に、歩ける点を「水がある」印にした列を渡して求める）。
    [[nodiscard]] std::vector<float> ComputeWalkDistances(const ValleyData& data) {
        std::vector<float> marks(data.m_walkable.size(), ValleyData::kNoWater);
        for (std::size_t i = 0; i < marks.size(); ++i) {
            if (data.m_walkable[i] != 0) {
                marks[i] = 0.0f;
            }
        }
        return ComputeValleyShoreDistances(marks);
    }

    /// @brief 水のかかる塊の段の上限を作る。
    [[nodiscard]] std::vector<std::uint8_t> ComputeChunkMaxLods(const ValleyData& data, const Engine::TerrainMeshSet& meshes) {
        std::vector<std::uint8_t> maxLods(meshes.GetChunkCount(), static_cast<std::uint8_t>(Engine::kTerrainLodCount - 1));
        for (std::uint32_t z = 0; z < ValleyData::kSampleCountZ; ++z) {
            for (std::uint32_t x = 0; x < ValleyData::kSampleCountX; ++x) {
                if (data.m_waterLevels[static_cast<std::size_t>(z) * ValleyData::kSampleCountX + x] == ValleyData::kNoWater) {
                    continue;
                }
                // 塊の境の点は両側の塊に入るが、片側だけでも段の差は継ぎ目の帯が埋める
                const std::uint32_t chunkX = std::min(x / ValleyTerrain::kChunkCellCount, meshes.m_chunkCountX - 1);
                const std::uint32_t chunkZ = std::min(z / ValleyTerrain::kChunkCellCount, meshes.m_chunkCountZ - 1);
                maxLods[static_cast<std::size_t>(chunkZ) * meshes.m_chunkCountX + chunkX] = kWaterChunkMaxLod;
            }
        }
        return maxLods;
    }
} // namespace

std::shared_ptr<const ValleyTerrain> TryCreateValleyTerrain(Engine::GraphicsDevice& device, std::shared_ptr<Engine::Shader> shader, const std::filesystem::path& directory) {
    std::optional<ValleyData> data = TryLoadValleyData(directory);
    if (!data.has_value()) {
        return nullptr;
    }
    std::optional<Engine::TerrainHeightField> field = Engine::TerrainHeightField::TryCreate(data->m_heights, ValleyData::kSampleCountX, ValleyData::kSampleCountZ, ValleyData::kCellSize);
    if (!field.has_value()) {
        return nullptr;
    }
    // 歩ける所の層を、ゲームの決まり（崖は 45° より急な所）で決め直す（歩ける所の見直しの w-1）
    data->m_walkable = ValleyWalkRules::ComputeWalkableLayer(*data, CampLayout::GetValleyCenter());
    std::optional<Engine::TerrainValueLayer> walkLayer = Engine::TerrainValueLayer::TryCreate(data->m_walkable, ValleyData::kSampleCountX, ValleyData::kSampleCountZ, ValleyData::kCellSize);
    if (!walkLayer.has_value()) {
        return nullptr;
    }
    std::optional<Engine::TerrainMeshSet> meshes = Engine::TryCreateTerrainMeshSet(device, *field, ValleyTerrain::kChunkCellCount);
    if (!meshes.has_value()) {
        return nullptr;
    }
    // 獣道（h2b-7。塗り分けと森の置き方の両方が使うので、先に探す）
    ValleyTrails trails = ValleyTrails::Compute(*data, CampLayout::GetValleyCenter());
    auto valley = std::make_shared<ValleyTerrain>();
    valley->m_chunkMaxLods = ComputeChunkMaxLods(*data, *meshes);
    // 大岩の場所（試作の書き出し）と小石の場所（s2a〜s2c）。読めなければ岩の無いまま続ける（Error は TryLoad が出す）
    valley->m_rocks = ValleyRocks::TryLoad(directory).value_or(ValleyRocks{});
    valley->m_rocks.m_stones = ValleyRocks::ComputeStones(*data);
    // 森（h2。拠点の真ん中は CampLayout の値）。地形の塗り分けが幹の位置を使うので、塗る前に置く（L3）
    valley->m_forest = ValleyForest::Compute(*data, valley->m_rocks, CampLayout::GetValleyCenter(), trails);
    auto surfaceMaps = std::make_shared<Engine::TerrainSurfaceMaps>();
    if (!surfaceMaps->Create(device, field->GetCellCountX(), field->GetCellCountZ()) ||
        !PaintSurface(*surfaceMaps, *field, ComputeValleyShoreDistances(data->m_waterLevels), ComputeWalkDistances(*data), trails.m_distances,
            ComputeTrunkNearness(valley->m_forest))) {
        return nullptr;
    }
    valley->m_trails = std::move(trails);
    valley->m_forestMeshes = TryCreateValleyForestMeshes(device, valley->m_forest);
    valley->m_campFire = TryCreateCampFireVisuals(device);
    valley->m_campTarp = CampTarp::TryCreate(device, *data, WalkPosition{ CampLayout::kValleyPrototypeX, ToEngineValleyZ(CampLayout::kValleyPrototypeZ) });
    valley->m_data = std::make_shared<const ValleyData>(std::move(*data));
    valley->m_field = std::make_shared<const Engine::TerrainHeightField>(std::move(*field));
    valley->m_meshes = std::make_shared<const Engine::TerrainMeshSet>(std::move(*meshes));
    valley->m_surfaceMaps = std::move(surfaceMaps);
    valley->m_walkLayer = std::make_shared<const Engine::TerrainValueLayer>(std::move(*walkLayer));
    valley->m_shader = std::move(shader);
    return valley;
}

std::vector<Engine::AssetRequest> ValleyGroundTextures::CollectPreloadRequests() {
    std::vector<Engine::AssetRequest> requests;
    for (const char* name : kGroundTextureNames) {
        const std::string base = std::string(kGroundTextureDirectory) + name;
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Texture, .m_path = base + "_Color.jpg", .m_textureColorSpace = Engine::TextureColorSpace::Color });
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Texture, .m_path = base + "_Normal.jpg", .m_textureColorSpace = Engine::TextureColorSpace::Data });
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Texture, .m_path = base + "_Surface.jpg", .m_textureColorSpace = Engine::TextureColorSpace::Data });
    }
    return requests;
}

ValleyGroundTextures ValleyGroundTextures::Load(Engine::AssetManager& assetManager) {
    ValleyGroundTextures textures;
    for (std::size_t i = 0; i < kLayerCount; ++i) {
        const std::string base = std::string(kGroundTextureDirectory) + kGroundTextureNames[i];
        textures.m_layers[i].m_color = assetManager.LoadTexture(base + "_Color.jpg", Engine::TextureColorSpace::Color);
        textures.m_layers[i].m_normal = assetManager.LoadTexture(base + "_Normal.jpg", Engine::TextureColorSpace::Data);
        textures.m_layers[i].m_surface = assetManager.LoadTexture(base + "_Surface.jpg", Engine::TextureColorSpace::Data);
    }
    return textures;
}

void ApplyValleyTerrain(Engine::TerrainComponent& component, const ValleyTerrain& valley, const ValleyGroundTextures& textures) {
    component.SetTerrain(valley.m_field, valley.m_meshes);
    component.SetChunkMaxLods(valley.m_chunkMaxLods);
    component.SetWalkableLayer(valley.m_walkLayer);
    auto material = std::make_shared<Engine::Material>(valley.m_shader, kTerrainColor);
    material->SetRoughness(kTerrainRoughness);
    component.SetMaterial(std::move(material));
    component.SetSurfaceMaps(valley.m_surfaceMaps);
    std::array<Engine::TerrainLayerDesc, kGroundLayerCount> layers;
    for (std::size_t index = 0; index < layers.size(); ++index) {
        const GroundLayerRule& rule = kGroundLayers[index];
        Engine::TerrainLayerDesc& layer = layers[index];
        const ValleyGroundTextures::Layer* const source = rule.m_textureIndex >= 0 ? &textures.m_layers[static_cast<std::size_t>(rule.m_textureIndex)] : nullptr;
        const bool hasTexture = source != nullptr && source->m_color != nullptr;
        // 絵があれば色は絵に倍率を掛け、無ければ決まりの色だけで描き、高さの混ぜも使わない
        layer.m_baseColor = hasTexture ? rule.m_textureTint : rule.m_fallbackColor;
        if (hasTexture) {
            layer.m_baseColorTexture = source->m_color;
            layer.m_normalTexture = source->m_normal;
            layer.m_surfaceTexture = source->m_surface;
        }
        layer.m_tileSize = rule.m_tileSize;
        layer.m_roughness = hasTexture ? 1.0f : kTerrainRoughness;
        layer.m_heightBlend = hasTexture && source->m_surface != nullptr ? rule.m_heightBlend : 0.0f;
        layer.m_isTriplanar = rule.m_isTriplanar;
    }
    component.SetLayers(layers);
}
