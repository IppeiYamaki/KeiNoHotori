#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Game/Camp/CampFireTextures.h"
#include "Game/Player/ValleyWalkRules.h"

namespace Engine {
    class GraphicsDevice;
    class Mesh;
    class Scene;
    class Shader;
} // namespace Engine

/// @brief 森から拾った枝 1 本の形（手続きの曲がった管。Y が大まかな軸で、両端の真ん中が原点。たき火の見直し 1）。
struct CampFireBranch final {
    std::shared_ptr<Engine::Mesh> m_mesh;
    Engine::Vector3 m_bottom; ///< 下の端（外の端。絵の v = 1）の芯の位置（ローカル）
    Engine::Vector3 m_top;    ///< 上の端（火の中へ向ける端。絵の v = 0）の芯の位置（ローカル）
    float m_radius = 0.0f;    ///< 付け根の半径（m。体積の火のカプセルの半径の元）
};

/// @brief 拠点のたき火の形と絵（GPU の物。GameMain の初期化で作り、ValleyTerrain が持つ）。
struct CampFireVisuals final {
    CampFireTextures m_textures;                       ///< 熾きと焦げた薪の絵
    std::shared_ptr<Engine::Mesh> m_sphere;            ///< 半径 0.5 の球（熾き・焦げ跡と灰）
    std::vector<CampFireBranch> m_branches;            ///< 薪にする枝（CampFire.cpp の kBranches と同じ順）
    std::vector<std::shared_ptr<Engine::Mesh>> m_stones; ///< 石の輪の石（手続きの割れた岩。幅 1 m・底が y = 0。置くときに縮める）
};

/// @brief たき火の形と絵を作る。
/// @return 作れなければ std::nullopt（たき火を置かない。理由は Texture と Mesh が Error で出す）
[[nodiscard]] std::optional<CampFireVisuals> TryCreateCampFireVisuals(Engine::GraphicsDevice& device);

/// @brief 拠点のたき火（FW12 の体積の火 FireVolumeComponent。置き方は FW12 の撮影用の Scene の PhotoSakuraScene::CreateCampfire を写した物。
///        森で拾った曲がった枝 18 本、熾き、焦げ跡と灰、割れた石 17 個の輪、揺れる明かり。2026-11-26。レーン F。計画 plan_campfire.md の見直し 1）。
namespace CampFire {
    /// @brief たき火を置く（位置は CampLayout::ComputeFire）。
    /// @param scene   置く Scene（OnLoad の中から呼ぶ）
    /// @param shader  標準の Pbr
    /// @param visuals たき火の形と絵
    /// @param rules   歩きの決まり（地面の高さを読む）
    /// @param center  テントの真ん中
    void Place(Engine::Scene& scene, const std::shared_ptr<Engine::Shader>& shader, const CampFireVisuals& visuals, const ValleyWalkRules& rules, const WalkPosition& center);
} // namespace CampFire

/// @brief たき火の明かりを、体積の火の熱で揺らす（明かりの GameObject に付ける。FW12 の PhotoSakuraScene::OnUpdate と同じ）。
class CampFireLight final : public Engine::Component {
public:
    /// @param fire         体積の火の GameObject
    /// @param firePosition 火の箱の底の真ん中（Engine の座標）
    void Setup(Engine::GameObjectHandle fire, const Engine::Vector3& firePosition);
    /// @brief 明かりの強さに掛ける倍率（1 がふだん。強い雨の間に弱める。DayClock が書く。w5）。
    void SetIntensityScale(float scale) { m_intensityScale = scale; }

private:
    void Update(float deltaTime) override;

    Engine::GameObjectHandle m_fire;
    Engine::Vector3 m_firePosition;
    float m_time = 0.0f;
    float m_heatAverage = 0.0f; ///< 熱の合計を、ゆっくり追った平均（明かりの強さの比の元）
    float m_intensityScale = 1.0f; ///< 明かりの強さの倍率（w5）
};
