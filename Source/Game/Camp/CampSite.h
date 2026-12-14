#pragma once

#include <memory>
#include <vector>

#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Game/Player/ValleyWalkRules.h"

namespace Engine {
    class Scene;
    class Shader;
} // namespace Engine

/// @brief 拠点のキャンプの道具を Scene に置く（並びは CampLayout。モデルはユーザーが用意した Assets/Models/Camp/ の GLB）。
/// @note  ランタンの光は付けない（形だけ。点の光と影は後の段）。
namespace CampSite {
    /// @brief 道具のモデルの裏読みの頼み（RiverScene::CollectPreloadRequests が足す）。
    [[nodiscard]] std::vector<Engine::AssetRequest> CollectPreloadRequests();

    /// @brief 道具を置く（読めないモデルは、LoadModel の Error を出して飛ばす）。
    /// @param scene  置く Scene（OnLoad の中から呼ぶ）
    /// @param shader モデルの材質のシェーダー（標準の Pbr）
    /// @param rules  歩きの決まり（地面の高さを読む）
    /// @param center テントの真ん中
    void Place(Engine::Scene& scene, const std::shared_ptr<Engine::Shader>& shader, const ValleyWalkRules& rules, const WalkPosition& center);
} // namespace CampSite
