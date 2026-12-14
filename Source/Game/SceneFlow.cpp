#include "Game/SceneFlow.h"

#include <utility>

#include "Engine/Scene/Scene.h"
#include "Game/Fishing/FishingRod.h"
#include "Game/River/ValleyTerrain.h"
#include "Game/Scenes/LoadingScene.h"
#include "Game/Scenes/TitleScene.h"
#include "Game/Scenes/RiverScene.h"

SceneFlow::SceneFlow(std::shared_ptr<Engine::Font> uiFont, std::shared_ptr<const ValleyTerrain> valley, std::shared_ptr<const FishingVisuals> fishingVisuals,
    std::shared_ptr<Engine::Shader> modelShader)
    : m_uiFont(std::move(uiFont)), m_valley(std::move(valley)), m_fishingVisuals(std::move(fishingVisuals)), m_modelShader(std::move(modelShader)) {}

SceneFlow::~SceneFlow() = default;

std::unique_ptr<Engine::Scene> SceneFlow::CreateTitle() const { return std::make_unique<TitleScene>(*this); }

std::unique_ptr<Engine::Scene> SceneFlow::CreateLoading() const { return std::make_unique<LoadingScene>(*this); }

std::unique_ptr<Engine::Scene> SceneFlow::CreateRiver(bool shouldFadeIn) const { return std::make_unique<RiverScene>(*this, shouldFadeIn); }
