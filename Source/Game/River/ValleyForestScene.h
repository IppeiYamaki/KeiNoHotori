#pragma once

#include <memory>
#include <vector>

#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Game/Player/ValleyWalkRules.h"

namespace Engine {
    class Scene;
    class Shader;
} // namespace Engine

struct ValleyTerrain;

/// @brief 谷の森を Scene に置く（森の段 h2。木・若木・低木・シダ・苔は VegetationComponent、倒木は MeshRenderer）。
class ValleyForestScene final {
public:
    /// @brief 裏で先に読む物（葉の絵と、シダと苔のモデル）。
    [[nodiscard]] static std::vector<Engine::AssetRequest> CollectPreloadRequests();

    /// @brief 森を置く（森の形が無ければ何もしない）。
    /// @param scene  置く Scene
    /// @param valley 谷の地形の材料（森の置き方と形）
    /// @param shader モデルの材質のシェーダー（草木の描き方は値とテクスチャだけを使う）
    static void Place(Engine::Scene& scene, const ValleyTerrain& valley, const std::shared_ptr<Engine::Shader>& shader);

    /// @brief 歩きの当たり（歩ける所の近くの幹と倒木。h2-9）。
    [[nodiscard]] static std::vector<WalkObstacle> ComputeObstacles(const ValleyTerrain& valley);
};
