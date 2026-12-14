#include "Game/Camp/CampSite.h"

#include <filesystem>
#include <string>
#include <utility>

#include "Engine/Graphics/Model.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Scene/Components/LightComponent.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/Components/Wetness.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Game/Camp/CampLayout.h"

namespace {
    /// @brief ランタンの明かりの、モデルの底からの高さ（m）、色、届く範囲（m。d3）。
    constexpr float kLanternLightHeight = 0.22f;
    const Engine::Vector3 kLanternColor(1.0f, 0.72f, 0.42f);
    constexpr float kLanternRange = 8.0f;
    /// @brief 道具の、雨の後に乾ききる秒（w2）。
    constexpr float kCampDryingTime = 180.0f;
} // namespace

std::vector<Engine::AssetRequest> CampSite::CollectPreloadRequests() {
    std::vector<Engine::AssetRequest> requests;
    for (const CampItem& item : CampLayout::GetItems()) {
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Model, .m_path = std::filesystem::path(item.m_path) });
    }
    return requests;
}

void CampSite::Place(Engine::Scene& scene, const std::shared_ptr<Engine::Shader>& shader, const ValleyWalkRules& rules, const WalkPosition& center) {
    Engine::AssetManager& assets = scene.GetServices().GetAssetManager();
    for (const CampPlacement& placement : CampLayout::ComputePlacements(rules, center)) {
        Engine::Model model = assets.LoadModel(std::filesystem::path(placement.m_path), shader);
        if (model.m_mesh == nullptr) {
            continue; // Error は LoadModel が出してある
        }
        // 名前は Camp_ とファイルの名前（拡張子を除く。椅子は 2 つ同じ名前になる）
        Engine::GameObject& object = scene.CreateObject("Camp_" + std::filesystem::path(placement.m_path).stem().string());
        Engine::Transform& transform = object.GetTransform();
        transform.SetLocalPosition(Engine::Vector3(placement.m_x, placement.m_y, placement.m_z));
        transform.SetLocalRotation(Engine::Quaternion::FromEuler(0.0f, placement.m_yaw, 0.0f));
        Engine::MeshRenderer& renderer = object.AddComponent<Engine::MeshRenderer>();
        renderer.SetMesh(std::move(model.m_mesh));
        renderer.SetMaterials(std::move(model.m_materials));
        // 雨で濡れる（布・木・金物。乾くのはふつうの物より遅い。w2）
        object.AddComponent<Engine::Wetness>().SetDryingTime(kCampDryingTime);
        // ランタンの中に暖かい橙の点光源（灯す強さは DayClock が時刻で決める。始めは消しておく。d3）
        if (std::filesystem::path(placement.m_path).stem() == "10_Camp_lantern") {
            Engine::GameObject& lanternLight = scene.CreateObject("CampLanternLight");
            lanternLight.GetTransform().SetLocalPosition(Engine::Vector3(placement.m_x, placement.m_y + kLanternLightHeight, placement.m_z));
            Engine::LightComponent& light = lanternLight.AddComponent<Engine::LightComponent>();
            light.SetType(Engine::LightType::Point);
            light.SetColor(kLanternColor);
            light.SetIntensity(0.0f);
            light.SetRange(kLanternRange);
        }
    }
}
