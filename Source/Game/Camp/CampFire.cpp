#include "Game/Camp/CampFire.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "Engine/Graphics/FireVolume/FireVolumeSettings.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshPrimitives.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Scene/Components/FireVolumeComponent.h"
#include "Engine/Scene/Components/LightComponent.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/Components/Wetness.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/Camp/CampFireStones.h"
#include "Game/Camp/CampLayout.h"

namespace {
    /// @brief 枝 1 本の作り方と置き方（たき火の見直し 1。森で拾った、曲がって太さの違う枝と木）。
    struct BranchShape final {
        float m_angleDegrees; ///< たき火の真ん中から見た向き（度。0 で +X）
        float m_tiltDegrees;  ///< 立てた向きから倒す角度（度。上の端が真ん中へ寄る向き）
        float m_length;       ///< 長さ（m）
        float m_radius;       ///< 付け根の半径（m）
        bool m_isCrossing;    ///< 上に渡す細い枝なら true（真ん中の近くに、ほぼ寝かせて置く）
        std::uint32_t m_seed; ///< 曲がり方と出っ張りの種
    };
    /// @brief たき火の大きさの倍率（ユーザーの答え「全部を 6 割に」。椅子は動かさない。計画 plan_settings_look.md の S4）。枝の長さと置き方・焦げ跡・熾き・明かりの高さに掛ける。
    ///        枝の太さは、細くしすぎると炎の升（2.5 cm）より細くなるので、別の倍率にする（撮影で決め直す仮の値）
    constexpr float kFireScale = 0.6f;
    constexpr float kBranchRadiusScale = 0.8f;
    /// @brief 枝の作り方に、たき火の大きさの倍率を掛ける。
    /// @param shape 表の枝（元の大きさ）
    /// @return 長さに kFireScale、半径に kBranchRadiusScale を掛けた枝
    [[nodiscard]] constexpr BranchShape ScaleBranch(const BranchShape& shape) {
        return { shape.m_angleDegrees, shape.m_tiltDegrees, shape.m_length * kFireScale, shape.m_radius * kBranchRadiusScale, shape.m_isCrossing, shape.m_seed };
    }
    /// @brief 枝 18 本（ユーザーの言葉「枝はもっとあってもいいかも 倍くらいあってもいいと思う」。付け根の半径は、太い枝 4.5〜6.5 cm、細い枝 2〜3.5 cm。太い 5 本を外へ倒して上の端を真ん中に寄せ、細い 4 本をその上に渡す）。長さと太さは揃えない。体積の火の薪の上限（10）に収める
    constexpr std::array<BranchShape, 18> kBranches = { {
        // 体積の火の燃料にする 10 本（太い 6 本と細い 4 本。薪の上限 10）
        { 14.0f, 60.0f, 0.95f, 0.065f, false, 11u },
        { 83.0f, 64.0f, 0.70f, 0.050f, false, 23u },
        { 160.0f, 58.0f, 1.05f, 0.060f, false, 37u },
        { 228.0f, 66.0f, 0.80f, 0.055f, false, 41u },
        { 301.0f, 62.0f, 0.60f, 0.045f, false, 53u },
        { 122.0f, 61.0f, 0.85f, 0.052f, false, 59u },
        { 40.0f, 80.0f, 0.65f, 0.032f, true, 67u },
        { 125.0f, 78.0f, 0.55f, 0.026f, true, 71u },
        { 205.0f, 82.0f, 0.75f, 0.035f, true, 83u },
        { 275.0f, 79.0f, 0.50f, 0.022f, true, 97u },
        // 形だけの 8 本（太さの違う枝を、すき間に寄せ掛け、細い枝を重ねて渡す）
        { 48.0f, 63.0f, 0.75f, 0.040f, false, 103u },
        { 192.0f, 57.0f, 0.90f, 0.048f, false, 107u },
        { 262.0f, 65.0f, 0.65f, 0.035f, false, 109u },
        { 338.0f, 59.0f, 0.85f, 0.050f, false, 113u },
        { 100.0f, 70.0f, 0.55f, 0.028f, false, 127u },
        { 170.0f, 81.0f, 0.60f, 0.020f, true, 131u },
        { 320.0f, 77.0f, 0.70f, 0.028f, true, 137u },
        { 245.0f, 83.0f, 0.45f, 0.018f, true, 139u },
    } };
    /// @brief 太い枝の上の端が、真ん中を越えて入る距離（m）と、細い枝の真ん中からの距離（m）と高さ（m）。
    constexpr float kBranchTopOverlap = 0.12f * kFireScale;
    constexpr float kCrossingOffset = 0.09f * kFireScale;
    constexpr float kCrossingHeight = 0.30f * kFireScale;
    /// @brief 枝の管の、長さの向きの節の数と、周りの点の数と、曲がる所の数の幅と、1 か所で曲がる角度の幅（度）。
    constexpr std::uint32_t kBranchSegments = 12;
    constexpr std::uint32_t kBranchSides = 8;
    constexpr std::uint32_t kMinBends = 3;
    constexpr std::uint32_t kMaxBends = 6;
    constexpr float kMinBendDegrees = 7.0f;
    constexpr float kMaxBendDegrees = 18.0f;

    /// @brief 石の絵（地形の岩肌の層と同じ絵。三平面で貼る。石の形と置き方は CampFireStones）。
    constexpr std::string_view kStoneColorPath = "Textures/Terrain/RockFace_Color.jpg";
    constexpr std::string_view kStoneNormalPath = "Textures/Terrain/RockFace_Normal.jpg";
    constexpr std::string_view kStoneSurfacePath = "Textures/Terrain/RockFace_Surface.jpg";
    constexpr float kStoneTileSize = 0.6f;
    /// @brief 焦げ跡と灰（不揃いな平たい物の数と、広がりの半径 m）。
    constexpr int kScorchCount = 7;
    constexpr float kScorchRadius = 0.22f * kFireScale;

    /// @brief 炎の明るさ（体積の火の明るさの倍率）。Game01 は昼なので、FW12 の見本の夜の 32 に昼の倍率 4 を掛けた 128 を元にし、たき火を 6 割にした S4 で 90 に下げた（撮影で決め直す仮の値）
    constexpr float kFireBrightness = 90.0f;
    /// @brief 燃料の出る速さ（1/秒。FW12 の既定 6 から下げる）と、芯の伸び（FW12 の既定 3 から下げる）。たき火を 6 割にした S4 の始めの値
    constexpr float kFireFuelRate = 4.0f;
    constexpr float kFireCoreBoost = 1.8f;
    /// @brief 煙が受ける昼の空の明るさの色（FW12 の見本の kDaySmokeColor）。
    const Engine::Vector3 kSmokeColor(0.32f, 0.31f, 0.30f);
    /// @brief たき火の明かりの色と、明るさの真ん中の値と、届く範囲（m。FW12 の見本と同じ）。
    const Engine::Vector3 kLightColor(1.0f, 0.52f, 0.22f);
    constexpr float kLightIntensity = 2.6f;
    constexpr float kLightRange = 7.0f;
    /// @brief 熱の合計の平均を追う速さ（1/秒）と、熱の比を明るさに写す指数と、明かりの高さの範囲（m）。
    constexpr float kHeatFollowRate = 0.6f;
    constexpr float kHeatResponse = 0.8f;
    constexpr float kLightMinHeight = 0.25f;
    constexpr float kLightMaxHeight = 1.0f * kFireScale;

    /// @brief 決まった乱数（0〜1）。
    [[nodiscard]] float Random01(std::uint32_t seed, std::uint32_t index) {
        std::uint32_t h = seed * 747796405u + index * 2891336453u + 1442695041u;
        h ^= h >> 16;
        h *= 2246822519u;
        h ^= h >> 13;
        h *= 3266489917u;
        h ^= h >> 16;
        return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
    }

    /// @brief 向き axis に垂直な、単位の 2 つの向き。
    void MakeFrame(const Engine::Vector3& axis, Engine::Vector3& normal, Engine::Vector3& binormal) {
        const Engine::Vector3 reference = std::abs(axis.x) < 0.9f ? Engine::Vector3(1.0f, 0.0f, 0.0f) : Engine::Vector3(0.0f, 0.0f, 1.0f);
        normal = axis.Cross(reference).Normalized();
        binormal = normal.Cross(axis).Normalized();
    }

    /// @brief 芯の線に沿った管を足す（周りに kBranchSides の点。u は周り、v は芯の点ごとの値）。
    void AppendTube(std::vector<Engine::VertexPositionNormalTexture>& vertices, std::vector<std::uint32_t>& indices, const std::vector<Engine::Vector3>& path,
        const std::vector<float>& radii, const std::vector<float>& vs) {
        const auto first = static_cast<std::uint32_t>(vertices.size());
        for (std::size_t i = 0; i < path.size(); ++i) {
            const Engine::Vector3 axis = (path[std::min(i + 1, path.size() - 1)] - path[i == 0 ? 0 : i - 1]).Normalized();
            Engine::Vector3 normal;
            Engine::Vector3 binormal;
            MakeFrame(axis, normal, binormal);
            for (std::uint32_t side = 0; side <= kBranchSides; ++side) {
                const float angle = Engine::Math::kPi * 2.0f * static_cast<float>(side) / static_cast<float>(kBranchSides);
                const Engine::Vector3 around = normal * std::cos(angle) + binormal * std::sin(angle);
                Engine::VertexPositionNormalTexture vertex;
                vertex.m_position = path[i] + around * radii[i];
                vertex.m_normal = around;
                vertex.m_texCoord = Engine::Vector2(static_cast<float>(side) / static_cast<float>(kBranchSides), vs[i]);
                vertices.push_back(vertex);
            }
        }
        const std::uint32_t ring = kBranchSides + 1;
        for (std::uint32_t i = 0; i + 1 < static_cast<std::uint32_t>(path.size()); ++i) {
            for (std::uint32_t side = 0; side < kBranchSides; ++side) {
                const std::uint32_t a = first + i * ring + side;
                const std::uint32_t b = a + ring;
                indices.insert(indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
            }
        }
    }

    /// @brief 管の端のふた（切り口）を足す。
    void AppendCap(std::vector<Engine::VertexPositionNormalTexture>& vertices, std::vector<std::uint32_t>& indices, const Engine::Vector3& center,
        const Engine::Vector3& outward, float radius, float v) {
        Engine::Vector3 normal;
        Engine::Vector3 binormal;
        MakeFrame(outward, normal, binormal);
        const auto first = static_cast<std::uint32_t>(vertices.size());
        Engine::VertexPositionNormalTexture middle;
        middle.m_position = center;
        middle.m_normal = outward;
        middle.m_texCoord = Engine::Vector2(0.5f, v);
        vertices.push_back(middle);
        for (std::uint32_t side = 0; side < kBranchSides; ++side) {
            const float angle = Engine::Math::kPi * 2.0f * static_cast<float>(side) / static_cast<float>(kBranchSides);
            Engine::VertexPositionNormalTexture vertex;
            vertex.m_position = center + (normal * std::cos(angle) + binormal * std::sin(angle)) * radius;
            vertex.m_normal = outward;
            vertex.m_texCoord = Engine::Vector2(static_cast<float>(side) / static_cast<float>(kBranchSides), v);
            vertices.push_back(vertex);
        }
        for (std::uint32_t side = 0; side < kBranchSides; ++side) {
            const std::uint32_t a = first + 1 + side;
            const std::uint32_t b = first + 1 + (side + 1) % kBranchSides;
            // 外を向く面が表になる向き（MakeFrame の向きの決まりで、外へ向く軸に対して normal → binormal は右回り）
            indices.insert(indices.end(), { first, b, a });
        }
    }

    /// @brief 枝 1 本の形を作る（下の端から上の端へ、曲がる所で向きを少しずつ変え、先へ細くし、短い枝の出っ張りを 0〜2 本付ける）。
    [[nodiscard]] std::optional<CampFireBranch> TryBuildBranch(Engine::GraphicsDevice& device, const BranchShape& shape) {
        // 芯の線: 上向きで始め、曲がる所で、横の向きの軸の周りに回す
        const std::uint32_t bendCount = kMinBends + static_cast<std::uint32_t>(Random01(shape.m_seed, 0u) * static_cast<float>(kMaxBends - kMinBends + 1)) % (kMaxBends - kMinBends + 1);
        std::vector<std::uint32_t> bendSegments;
        for (std::uint32_t i = 0; i < bendCount; ++i) {
            bendSegments.push_back(1u + static_cast<std::uint32_t>(Random01(shape.m_seed, 10u + i) * static_cast<float>(kBranchSegments - 2)));
        }
        std::vector<Engine::Vector3> path{ Engine::Vector3(0.0f, 0.0f, 0.0f) };
        Engine::Vector3 direction(0.0f, 1.0f, 0.0f);
        const float step = shape.m_length / static_cast<float>(kBranchSegments);
        for (std::uint32_t segment = 0; segment < kBranchSegments; ++segment) {
            for (std::uint32_t i = 0; i < bendCount; ++i) {
                if (bendSegments[i] == segment) {
                    const float axisAngle = Random01(shape.m_seed, 20u + i) * Engine::Math::kPi * 2.0f;
                    const float bend = Engine::Math::ToRadians(kMinBendDegrees + (kMaxBendDegrees - kMinBendDegrees) * Random01(shape.m_seed, 30u + i));
                    direction = Engine::Quaternion::FromAxisAngle(Engine::Vector3(std::cos(axisAngle), 0.0f, std::sin(axisAngle)), bend).Rotate(direction).Normalized();
                }
            }
            path.push_back(path.back() + direction * step);
        }
        // 両端の真ん中を原点にし、両端を結ぶ向きを +Y に回す（置くときの傾きを、両端の向きで決めるため）
        const Engine::Vector3 middle = (path.front() + path.back()) * 0.5f;
        const Engine::Vector3 chord = (path.back() - path.front()).Normalized();
        const Engine::Vector3 rotationAxis = chord.Cross(Engine::Vector3::Up());
        const float rotationAngle = std::acos(std::clamp(chord.Dot(Engine::Vector3::Up()), -1.0f, 1.0f));
        const Engine::Quaternion align = rotationAxis.Length() > 1.0e-5f ? Engine::Quaternion::FromAxisAngle(rotationAxis.Normalized(), rotationAngle) : Engine::Quaternion::Identity();
        for (Engine::Vector3& point : path) {
            point = align.Rotate(point - middle);
        }
        // 太さ: 付け根から先へ細くし、こぶのように少し揺らす
        std::vector<float> radii;
        std::vector<float> vs;
        for (std::size_t i = 0; i < path.size(); ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(path.size() - 1);
            radii.push_back(shape.m_radius * (1.0f - 0.45f * t) * (1.0f + 0.09f * std::sin(9.0f * t + static_cast<float>(shape.m_seed))));
            vs.push_back(1.0f - t); // 下の端が v = 1、火の中へ向ける上の端が v = 0（焦げた薪の絵の向き）
        }
        std::vector<Engine::VertexPositionNormalTexture> vertices;
        std::vector<std::uint32_t> indices;
        AppendTube(vertices, indices, path, radii, vs);
        AppendCap(vertices, indices, path.front(), (path.front() - path[1]).Normalized(), radii.front(), 1.0f);
        AppendCap(vertices, indices, path.back(), (path.back() - path[path.size() - 2]).Normalized(), radii.back(), 0.0f);
        // 出っ張り（折れた小枝）: 0〜2 本。付け根の 3〜8 割の所から、斜めに短く出す
        const auto stubCount = static_cast<std::uint32_t>(Random01(shape.m_seed, 40u) * 3.0f) % 3u;
        for (std::uint32_t stub = 0; stub < stubCount; ++stub) {
            const auto at = static_cast<std::size_t>((0.3f + 0.5f * Random01(shape.m_seed, 50u + stub)) * static_cast<float>(path.size() - 1));
            const Engine::Vector3 axis = (path[at + 1] - path[at]).Normalized();
            Engine::Vector3 normal;
            Engine::Vector3 binormal;
            MakeFrame(axis, normal, binormal);
            const float around = Random01(shape.m_seed, 60u + stub) * Engine::Math::kPi * 2.0f;
            const Engine::Vector3 side = normal * std::cos(around) + binormal * std::sin(around);
            const Engine::Vector3 stubDirection = (axis * 0.8f + side).Normalized();
            const float stubLength = 0.05f + 0.08f * Random01(shape.m_seed, 70u + stub);
            const float stubRadius = radii[at] * 0.45f;
            std::vector<Engine::Vector3> stubPath;
            std::vector<float> stubRadii;
            std::vector<float> stubVs;
            for (int i = 0; i <= 3; ++i) {
                const float t = static_cast<float>(i) / 3.0f;
                stubPath.push_back(path[at] + side * (radii[at] * 0.5f) + stubDirection * (stubLength * t));
                stubRadii.push_back(stubRadius * (1.0f - 0.6f * t));
                stubVs.push_back(vs[at]);
            }
            AppendTube(vertices, indices, stubPath, stubRadii, stubVs);
            AppendCap(vertices, indices, stubPath.back(), stubDirection, stubRadii.back(), vs[at]);
        }
        CampFireBranch branch;
        branch.m_mesh = std::make_shared<Engine::Mesh>();
        if (!branch.m_mesh->Create(device, vertices, indices)) {
            return std::nullopt;
        }
        branch.m_bottom = path.front();
        branch.m_top = path.back();
        branch.m_radius = shape.m_radius;
        return branch;
    }

    /// @brief 火の箱の角（置いた位置から、箱の幅の半分ずつ引いた所）。
    [[nodiscard]] Engine::Vector3 ComputeFireBoxMin(const Engine::Vector3& firePosition) {
        return firePosition - Engine::Vector3(static_cast<float>(Engine::kFireVolumeGridX) * Engine::kFireVolumeCellSize * 0.5f, 0.0f,
                                  static_cast<float>(Engine::kFireVolumeGridZ) * Engine::kFireVolumeCellSize * 0.5f);
    }

    [[nodiscard]] std::shared_ptr<Engine::Material> MakePbr(const std::shared_ptr<Engine::Shader>& shader, const Engine::Vector4& color, float roughness) {
        auto material = std::make_shared<Engine::Material>(shader, color);
        material->SetMetallic(0.0f);
        material->SetRoughness(roughness);
        return material;
    }

    /// @brief 雨で濡れる石と枝の、乾ききる秒（たき火の熱で、ふつうの物より早く乾く。w2）。
    constexpr float kFireSideDryingTime = 60.0f;

    Engine::GameObject& CreateMeshObject(Engine::Scene& scene, const std::string& name, const std::shared_ptr<Engine::Mesh>& mesh, std::shared_ptr<Engine::Material> material,
        const Engine::Vector3& position, const Engine::Vector3& scale, const Engine::Quaternion& rotation = Engine::Quaternion::Identity()) {
        Engine::GameObject& object = scene.CreateObject(name);
        Engine::Transform& transform = object.GetTransform();
        transform.SetLocalPosition(position);
        transform.SetLocalRotation(rotation);
        transform.SetLocalScale(scale);
        Engine::MeshRenderer& renderer = object.AddComponent<Engine::MeshRenderer>();
        renderer.SetMesh(mesh);
        renderer.SetMaterials({ std::move(material) });
        return object;
    }

    /// @brief 雨で濡れるようにする（石と枝。灰と熾き火は熱いので濡らさない。w2）。
    void AddRainWetness(Engine::GameObject& object) {
        Engine::Wetness& wetness = object.AddComponent<Engine::Wetness>();
        wetness.SetDryingTime(kFireSideDryingTime);
    }
} // namespace

std::optional<CampFireVisuals> TryCreateCampFireVisuals(Engine::GraphicsDevice& device) {
    std::optional<CampFireTextures> textures = TryCreateCampFireTextures(device);
    if (!textures.has_value()) {
        return std::nullopt;
    }
    CampFireVisuals visuals;
    visuals.m_textures = std::move(*textures);
    visuals.m_sphere = Engine::CreateSphereMesh(device, 0.5f);
    if (visuals.m_sphere == nullptr) {
        return std::nullopt;
    }
    for (const BranchShape& shape : kBranches) {
        std::optional<CampFireBranch> branch = TryBuildBranch(device, ScaleBranch(shape));
        if (!branch.has_value()) {
            return std::nullopt;
        }
        visuals.m_branches.push_back(std::move(*branch));
    }
    // 石: 手続きの岩（割れた切り口のある形）を、幅 1 m で作る（CampFireStones）
    for (std::uint32_t variant = 0; variant < CampFireStones::kVariantCount; ++variant) {
        const std::optional<Engine::MeshGeometry> geometry = CampFireStones::TryMakeGeometry(variant);
        if (!geometry.has_value()) {
            return std::nullopt;
        }
        auto mesh = std::make_shared<Engine::Mesh>();
        if (!mesh->Create(device, geometry->m_vertices, geometry->m_indices)) {
            return std::nullopt;
        }
        visuals.m_stones.push_back(std::move(mesh));
    }
    return visuals;
}

void CampFire::Place(Engine::Scene& scene, const std::shared_ptr<Engine::Shader>& shader, const CampFireVisuals& visuals, const ValleyWalkRules& rules, const WalkPosition& center) {
    Engine::AssetManager& assets = scene.GetServices().GetAssetManager();
    const WalkPosition fire = CampLayout::ComputeFire(center);
    const Engine::Vector3 firePosition(fire.m_x, CampLayout::ComputeFireHeight(rules, center), fire.m_z);

    // 石の輪（そこらから集めた割れた石を 17 個、大きさと向きを不揃いにして、すき間なく並べる。地形の岩肌の絵を三平面で貼り、火の熱で少し煤けた色）
    auto stoneMaterial = MakePbr(shader, Engine::Vector4(0.72f, 0.70f, 0.68f, 1.0f), 0.9f);
    stoneMaterial->SetBaseColorTexture(assets.LoadTexture(std::filesystem::path(kStoneColorPath), Engine::TextureColorSpace::Color));
    stoneMaterial->SetNormalTexture(assets.LoadTexture(std::filesystem::path(kStoneNormalPath), Engine::TextureColorSpace::Data));
    stoneMaterial->SetMetallicRoughnessTexture(assets.LoadTexture(std::filesystem::path(kStoneSurfacePath), Engine::TextureColorSpace::Data));
    stoneMaterial->SetOcclusionTexture(assets.LoadTexture(std::filesystem::path(kStoneSurfacePath), Engine::TextureColorSpace::Data));
    stoneMaterial->SetTriplanar(kStoneTileSize);
    const std::vector<CampFireStone> stones = CampFireStones::ComputePlacements();
    for (std::size_t i = 0; i < stones.size() && stones[i].m_variant < visuals.m_stones.size(); ++i) {
        AddRainWetness(CreateMeshObject(scene, std::format("CampFireStone{}", i), visuals.m_stones[stones[i].m_variant], stoneMaterial, firePosition + stones[i].m_offset,
            Engine::Vector3(stones[i].m_width, stones[i].m_width, stones[i].m_width), stones[i].m_rotation));
    }
    // 焦げ跡と灰（不揃いな平たい物を重ねてずらし、地面にほぼ沈める。縁がまるい 1 枚の円盤にしない）
    for (int i = 0; i < kScorchCount; ++i) {
        const auto key = static_cast<std::uint32_t>(i);
        const float angle = Random01(601u, key) * Engine::Math::kPi * 2.0f;
        const float distance = kScorchRadius * std::sqrt(Random01(603u, key));
        const float shade = i < 3 ? 0.05f + 0.03f * Random01(605u, key) : 0.22f + 0.12f * Random01(605u, key); // 黒い焦げ跡と、明るい灰色の灰
        const float sizeX = (0.28f + 0.2f * Random01(607u, key)) * kFireScale;
        const float sizeZ = (0.22f + 0.18f * Random01(609u, key)) * kFireScale;
        CreateMeshObject(scene, std::format("CampFireAsh{}", i), visuals.m_sphere, MakePbr(shader, Engine::Vector4(shade, shade * 0.96f, shade * 0.92f, 1.0f), 0.97f),
            firePosition + Engine::Vector3(std::cos(angle) * distance, -0.008f + 0.004f * static_cast<float>(i % 3), std::sin(angle) * distance), Engine::Vector3(sizeX, 0.035f, sizeZ),
            Engine::Quaternion::FromAxisAngle(Engine::Vector3::Up(), Random01(611u, key) * Engine::Math::kPi));
    }
    // 熾きの山: 内の平たい山。炭の塊の割れ目が光る
    auto emberMaterial = MakePbr(shader, Engine::Vector4(1.0f, 1.0f, 1.0f, 1.0f), 0.9f);
    emberMaterial->SetEmissiveColor(Engine::Vector3(1.0f, 0.32f, 0.06f));
    emberMaterial->SetEmissionStrength(2.4f);
    emberMaterial->SetBaseColorTexture(visuals.m_textures.m_emberBaseColor);
    emberMaterial->SetEmissiveTexture(visuals.m_textures.m_emberEmissive);
    // 熾きは、不揃いな小さな塊を 5 つ寄せる（縁がまるい 1 枚の円盤にしない）
    for (int i = 0; i < 5; ++i) {
        const auto key = static_cast<std::uint32_t>(i);
        const float angle = Random01(621u, key) * Engine::Math::kPi * 2.0f;
        const float distance = 0.12f * kFireScale * std::sqrt(Random01(623u, key));
        CreateMeshObject(scene, std::format("CampFireEmbers{}", i), visuals.m_sphere, emberMaterial,
            firePosition + Engine::Vector3(std::cos(angle) * distance, 0.01f, std::sin(angle) * distance),
            Engine::Vector3((0.16f + 0.12f * Random01(625u, key)) * kFireScale, 0.06f + 0.04f * Random01(627u, key), (0.14f + 0.1f * Random01(629u, key)) * kFireScale),
            Engine::Quaternion::FromAxisAngle(Engine::Vector3::Up(), Random01(631u, key) * Engine::Math::kPi));
    }

    // 枝 18 本の寄せ掛け（初めの 10 本を体積の火の燃料にする）。焦げた材質は、上の端（v = 0）ほど黒い炭で、割れ目が赤く光り、外の端は樹皮の茶
    auto branchMaterial = MakePbr(shader, Engine::Vector4(1.0f, 1.0f, 1.0f, 1.0f), 0.85f);
    branchMaterial->SetBaseColorTexture(visuals.m_textures.m_charBaseColor);
    branchMaterial->SetEmissiveTexture(visuals.m_textures.m_charEmissive);
    branchMaterial->SetEmissiveColor(Engine::Vector3(1.0f, 0.28f, 0.05f));
    branchMaterial->SetEmissionStrength(3.0f);
    // 体積の火へ渡す薪（枝の両端を結ぶカプセル。位置は火の箱の角から）
    Engine::FireVolumeSettings fireSettings;
    fireSettings.m_fuelRate = kFireFuelRate;
    const Engine::Vector3 fireBoxMin = ComputeFireBoxMin(firePosition);
    const std::size_t branchCount = std::min(kBranches.size(), visuals.m_branches.size());
    for (std::size_t i = 0; i < branchCount; ++i) {
        const BranchShape shape = ScaleBranch(kBranches[i]);
        const CampFireBranch& branch = visuals.m_branches[i];
        const float angle = Engine::Math::ToRadians(shape.m_angleDegrees);
        const float tilt = Engine::Math::ToRadians(shape.m_tiltDegrees);
        const Engine::Vector3 outward(std::cos(angle), 0.0f, std::sin(angle));
        const Engine::Vector3 axis = outward.Cross(Engine::Vector3::Up());
        // 枝の両端を結ぶ線の周りにも回し、曲がりの向きを枝ごとに変える
        const Engine::Quaternion roll = Engine::Quaternion::FromAxisAngle(Engine::Vector3::Up(), Random01(701u, static_cast<std::uint32_t>(i)) * Engine::Math::kPi * 2.0f);
        const Engine::Quaternion rotation = Engine::Quaternion::FromAxisAngle(axis, tilt) * roll;
        // 太い枝は、下の端を地面に着け、上の端を真ん中の少し向こうへ寄せる。細い枝は、真ん中の近くに、ほぼ寝かせて渡す
        const float halfLength = 0.5f * shape.m_length;
        const float offset = shape.m_isCrossing ? kCrossingOffset : halfLength * std::sin(tilt) - kBranchTopOverlap;
        const float height = shape.m_isCrossing ? kCrossingHeight : halfLength * std::cos(tilt) + shape.m_radius * 0.6f;
        const Engine::Vector3 branchCenter = firePosition + outward * offset + Engine::Vector3(0.0f, height, 0.0f);
        AddRainWetness(CreateMeshObject(scene, std::format("CampFireBranch{}", i), branch.m_mesh, branchMaterial, branchCenter, Engine::Vector3(1.0f, 1.0f, 1.0f), rotation));
        if (i < fireSettings.m_logs.size()) {
            Engine::FireVolumeLog& log = fireSettings.m_logs[i];
            log.m_start = branchCenter + rotation.Rotate(branch.m_bottom) - fireBoxMin;
            log.m_end = branchCenter + rotation.Rotate(branch.m_top) - fireBoxMin;
            log.m_radius = branch.m_radius;
        }
    }
    fireSettings.m_logCount = static_cast<std::uint32_t>(std::min(branchCount, fireSettings.m_logs.size()));

    // 体積の火: 火の箱の底の真ん中をたき火の位置に置く（計算と描画は FireVolumePass）。昼なので炎を明るくし、煙は昼の空の色の光を受ける
    Engine::GameObject& fireVolume = scene.CreateObject("CampFireVolume");
    fireVolume.GetTransform().SetLocalPosition(firePosition);
    Engine::FireVolumeComponent& component = fireVolume.AddComponent<Engine::FireVolumeComponent>();
    component.SetSettings(fireSettings);
    Engine::FireVolumeRenderSettings renderSettings = component.GetRenderSettings();
    renderSettings.m_brightness = kFireBrightness;
    renderSettings.m_coreBoost = kFireCoreBoost;
    renderSettings.m_smokeColor = kSmokeColor;
    component.SetRenderSettings(renderSettings);

    // たき火の明かり（橙の点光源。強さと高さは CampFireLight が熱で揺らす）
    Engine::GameObject& fireLight = scene.CreateObject("CampFireLight");
    fireLight.GetTransform().SetLocalPosition(firePosition + Engine::Vector3(0.0f, 0.55f * kFireScale, 0.0f));
    Engine::LightComponent& light = fireLight.AddComponent<Engine::LightComponent>();
    light.SetType(Engine::LightType::Point);
    light.SetColor(kLightColor);
    light.SetIntensity(kLightIntensity);
    light.SetRange(kLightRange);
    fireLight.AddComponent<CampFireLight>().Setup(fireVolume.GetHandle(), firePosition);
}

void CampFireLight::Setup(Engine::GameObjectHandle fire, const Engine::Vector3& firePosition) {
    m_fire = fire;
    m_firePosition = firePosition;
}

void CampFireLight::Update(float deltaTime) {
    // 体積の火が読み戻した熱の合計で強さを、熱の中心で位置を決める。熱の合計は、ゆっくり追う平均との比にして、平均の明るさを kLightIntensity にそろえる。
    // まだ読めていなければ、周期の違う sin の和で揺らす
    m_time += deltaTime;
    Engine::LightComponent& light = GetGameObject().GetComponent<Engine::LightComponent>();
    const Engine::GameObject* const fire = GetScene().Resolve(m_fire);
    const Engine::FireVolumeHeatStats* const heat = fire != nullptr ? &fire->GetComponent<Engine::FireVolumeComponent>().GetHeatStats() : nullptr;
    if (heat != nullptr && heat->m_isValid && heat->m_total > 0.0f) {
        m_heatAverage = m_heatAverage > 0.0f ? m_heatAverage + (heat->m_total - m_heatAverage) * std::min(deltaTime * kHeatFollowRate, 1.0f) : heat->m_total;
        const float ratio = std::clamp(heat->m_total / m_heatAverage, 0.4f, 2.0f);
        light.SetIntensity(kLightIntensity * m_intensityScale * std::pow(ratio, kHeatResponse));
        const Engine::Vector3 heatCenter = ComputeFireBoxMin(m_firePosition) + heat->m_center;
        GetGameObject().GetTransform().SetLocalPosition(
            Engine::Vector3(heatCenter.x, m_firePosition.y + std::clamp(heatCenter.y - m_firePosition.y, kLightMinHeight, kLightMaxHeight), heatCenter.z));
    }
    else {
        const float flicker = 1.0f + 0.12f * std::sin(13.0f * m_time) + 0.08f * std::sin(29.0f * m_time + 1.3f) + 0.05f * std::sin(41.0f * m_time + 2.1f);
        light.SetIntensity(kLightIntensity * m_intensityScale * flicker);
    }
}
