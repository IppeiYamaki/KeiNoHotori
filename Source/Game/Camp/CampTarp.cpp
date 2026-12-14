#include "Game/Camp/CampTarp.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <vector>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshPrimitives.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/Components/Wetness.h"
#include "Engine/Scene/Components/WetnessVolume.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/Player/ValleyWalkRules.h"

namespace {
    /// @brief 布の格子の分け方（長い辺、短い辺）。
    constexpr int kClothSegmentsAlong = 16;
    constexpr int kClothSegmentsAcross = 10;
    /// @brief 布の色（くすんだオリーブ）と粗さ、柱の色（黒い金物）と半径（m）。
    const Engine::Vector4 kClothColor(0.36f, 0.37f, 0.28f, 1.0f);
    constexpr float kClothRoughness = 0.85f;
    const Engine::Vector4 kPoleColor(0.10f, 0.10f, 0.11f, 1.0f);
    constexpr float kPoleRadius = 0.022f;
    /// @brief 柱の上の、布の角を留める所の、柱の頭からの下がり（m）。
    constexpr float kClothCornerDrop = 0.04f;
    /// @brief 布が乾ききる秒（雨の後。w2）。
    constexpr float kClothDryingTime = 240.0f;

    /// @brief 長い辺の向き −・+（sa）と短い辺の向き −・+（sb）の柱の番号（CampTarpLayout::m_poles の順）。
    [[nodiscard]] std::size_t PoleIndex(int sa, int sb) { return static_cast<std::size_t>((sa > 0 ? 2 : 0) + (sb > 0 ? 1 : 0)); }
} // namespace

std::optional<CampTarpVisuals> CampTarp::TryCreate(Engine::GraphicsDevice& device, const ValleyData& data, const WalkPosition& center) {
    const ValleyWalkRules rules(data);
    CampTarpVisuals visuals;
    visuals.m_layout = CampLayout::ComputeTarp(center);
    const CampTarpLayout& layout = visuals.m_layout;
    visuals.m_groundY = rules.SampleHeight(layout.m_center);
    // 柱: 短い辺の向き + の側（たき火の側）を高くする
    std::array<Engine::Vector3, 4> corners{};
    for (std::size_t i = 0; i < 4; ++i) {
        const WalkPosition& pole = layout.m_poles[i];
        visuals.m_poleBases[i] = Engine::Vector3(pole.m_x, rules.SampleHeight(pole), pole.m_z);
        visuals.m_poleHeights[i] = (i % 2 == 1) ? kHighPoleHeight : kLowPoleHeight;
        corners[i] = visuals.m_poleBases[i] + Engine::Vector3(0.0f, visuals.m_poleHeights[i] - kClothCornerDrop, 0.0f);
    }
    // 布: 4 つの角の間を双線形でつなぎ、真ん中ほど下げる
    std::vector<Engine::VertexPositionNormalTexture> vertices;
    std::vector<std::uint32_t> indices;
    const auto positionAt = [&](float s, float t) {
        // s は長い辺の向き（0〜1）、t は短い辺の向き（0〜1）
        const Engine::Vector3 low = corners[PoleIndex(-1, -1)] * (1.0f - s) + corners[PoleIndex(1, -1)] * s;
        const Engine::Vector3 high = corners[PoleIndex(-1, 1)] * (1.0f - s) + corners[PoleIndex(1, 1)] * s;
        Engine::Vector3 position = low * (1.0f - t) + high * t;
        const float u = 2.0f * s - 1.0f;
        const float v = 2.0f * t - 1.0f;
        position.y -= kClothSag * (1.0f - u * u) * (1.0f - v * v);
        return position;
    };
    float lowest = 1.0e9f;
    for (int j = 0; j <= kClothSegmentsAcross; ++j) {
        for (int i = 0; i <= kClothSegmentsAlong; ++i) {
            const float s = static_cast<float>(i) / kClothSegmentsAlong;
            const float t = static_cast<float>(j) / kClothSegmentsAcross;
            constexpr float kEpsilon = 0.01f;
            const Engine::Vector3 position = positionAt(s, t);
            const Engine::Vector3 ds = positionAt(std::min(s + kEpsilon, 1.0f), t) - positionAt(std::max(s - kEpsilon, 0.0f), t);
            const Engine::Vector3 dt = positionAt(s, std::min(t + kEpsilon, 1.0f)) - positionAt(s, std::max(t - kEpsilon, 0.0f));
            Engine::Vector3 normal = (dt).Cross(ds);
            if (normal.y < 0.0f) {
                normal = normal * -1.0f;
            }
            Engine::VertexPositionNormalTexture vertex;
            vertex.m_position = position;
            vertex.m_normal = normal.Normalized();
            vertex.m_texCoord = Engine::Vector2(s, t);
            vertices.push_back(vertex);
            lowest = std::min(lowest, position.y);
        }
    }
    const auto index = [](int i, int j) { return static_cast<std::uint32_t>(j * (kClothSegmentsAlong + 1) + i); };
    for (int j = 0; j < kClothSegmentsAcross; ++j) {
        for (int i = 0; i < kClothSegmentsAlong; ++i) {
            // 上から見て時計回り（上の面が表）。裏は材質の両面で描く
            const std::uint32_t a = index(i, j);
            const std::uint32_t b = index(i + 1, j);
            const std::uint32_t c = index(i, j + 1);
            const std::uint32_t d = index(i + 1, j + 1);
            const Engine::Vector3 faceNormal = (vertices[c].m_position - vertices[a].m_position).Cross(vertices[b].m_position - vertices[a].m_position);
            if (faceNormal.y >= 0.0f) {
                indices.insert(indices.end(), { a, c, b, b, c, d });
            }
            else {
                indices.insert(indices.end(), { a, b, c, b, d, c });
            }
        }
    }
    visuals.m_lowestRoof = lowest - visuals.m_groundY;
    visuals.m_cloth = std::make_shared<Engine::Mesh>();
    if (!visuals.m_cloth->Create(device, vertices, indices)) {
        return std::nullopt;
    }
    visuals.m_pole = Engine::CreateCylinderMesh(device, 1.0f, 1.0f, 12);
    if (visuals.m_pole == nullptr) {
        return std::nullopt;
    }
    return visuals;
}

WeatherEffects::Shelter CampTarp::Place(Engine::Scene& scene, const std::shared_ptr<Engine::Shader>& shader, const CampTarpVisuals& visuals) {
    const CampTarpLayout& layout = visuals.m_layout;
    // 布（雨で濡れる。両面を描く）
    auto clothMaterial = std::make_shared<Engine::Material>(shader, kClothColor);
    clothMaterial->SetMetallic(0.0f);
    clothMaterial->SetRoughness(kClothRoughness);
    clothMaterial->SetDoubleSided(true);
    // 形はワールドの座標で作ってあるので、GameObject は原点に置く（Wetness が雨を見る原点は谷の端で、雨よけの箱の外）
    Engine::GameObject& cloth = scene.CreateObject("CampTarpCloth");
    Engine::MeshRenderer& clothRenderer = cloth.AddComponent<Engine::MeshRenderer>();
    clothRenderer.SetMesh(visuals.m_cloth);
    clothRenderer.SetMaterials({ clothMaterial });
    cloth.AddComponent<Engine::Wetness>().SetDryingTime(kClothDryingTime);
    // 柱（円柱は真ん中が原点なので、半分上げる）
    auto poleMaterial = std::make_shared<Engine::Material>(shader, kPoleColor);
    poleMaterial->SetMetallic(0.6f);
    poleMaterial->SetRoughness(0.5f);
    for (std::size_t i = 0; i < visuals.m_poleBases.size(); ++i) {
        Engine::GameObject& pole = scene.CreateObject(std::format("CampTarpPole{}", i));
        Engine::Transform& transform = pole.GetTransform();
        transform.SetLocalPosition(visuals.m_poleBases[i] + Engine::Vector3(0.0f, visuals.m_poleHeights[i] * 0.5f, 0.0f));
        transform.SetLocalScale(Engine::Vector3(kPoleRadius, visuals.m_poleHeights[i], kPoleRadius));
        Engine::MeshRenderer& renderer = pole.AddComponent<Engine::MeshRenderer>();
        renderer.SetMesh(visuals.m_pole);
        renderer.SetMaterials({ poleMaterial });
    }
    // 雨よけの箱（布の下。道具の原点が入る高さまで）
    WeatherEffects::Shelter shelter;
    shelter.m_center = Engine::Vector3(layout.m_center.m_x, visuals.m_groundY, layout.m_center.m_z);
    shelter.m_halfX = layout.m_halfWidth;
    shelter.m_halfZ = layout.m_halfLength;
    shelter.m_yaw = layout.m_yaw;
    const float boxHeight = visuals.m_lowestRoof;
    Engine::GameObject& volume = scene.CreateObject("CampTarpShelter");
    Engine::Transform& volumeTransform = volume.GetTransform();
    volumeTransform.SetLocalPosition(shelter.m_center + Engine::Vector3(0.0f, (boxHeight - 0.5f) * 0.5f, 0.0f));
    volumeTransform.SetLocalRotation(Engine::Quaternion::FromEuler(0.0f, layout.m_yaw, 0.0f));
    Engine::WetnessVolume& wetnessVolume = volume.AddComponent<Engine::WetnessVolume>();
    wetnessVolume.SetMode(Engine::WetnessVolumeMode::RainShelter);
    wetnessVolume.SetSize(Engine::Vector3(layout.m_halfWidth * 2.0f, boxHeight + 0.5f, layout.m_halfLength * 2.0f));
    // 雨の音は目の高さで見るので、屋根の高さは一番高い柱にする（低い辺の下でも、屋根を打つ音にする）
    shelter.m_roofHeight = kHighPoleHeight;
    return shelter;
}
