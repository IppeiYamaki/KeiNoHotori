#pragma once

#include <array>
#include <memory>
#include <optional>

#include "Engine/Utility/Math/Vector3.h"
#include "Game/Camp/CampLayout.h"
#include "Game/Day/WeatherEffects.h"
#include "Game/River/ValleyData.h"

namespace Engine {
    class GraphicsDevice;
    class Mesh;
    class Scene;
    class Shader;
} // namespace Engine

/// @brief 拠点のタープの形（GPU の物。谷を作る時に作り、ValleyTerrain が持つ。計画 plan_weather.md の問 7）。
struct CampTarpVisuals final {
    CampTarpLayout m_layout;                     ///< 並び
    std::shared_ptr<Engine::Mesh> m_cloth;       ///< 布（ワールドの座標の格子。少したるむ）
    std::shared_ptr<Engine::Mesh> m_pole;        ///< 柱（半径 1、高さ 1 の円柱。底が y = 0。置くときに伸ばす）
    std::array<Engine::Vector3, 4> m_poleBases{}; ///< 柱の根元（地面の上）
    std::array<float, 4> m_poleHeights{};        ///< 柱の高さ（m）
    float m_groundY = 0.0f;                      ///< 真ん中の地面の高さ
    float m_lowestRoof = 0.0f;                   ///< 布の一番低い所の、真ん中の地面からの高さ（雨よけの箱の高さ）
};

/// @brief 拠点のタープ（手続きの布と柱 4 本。下は雨よけ）。
namespace CampTarp {
    /// @brief 柱の高さ（m。たき火の側の長い辺を高くし、反対へ雨を流す）と、布の真ん中のたるみ（m）。
    inline constexpr float kHighPoleHeight = 2.45f;
    inline constexpr float kLowPoleHeight = 1.85f;
    inline constexpr float kClothSag = 0.15f;

    /// @brief 形を作る。
    /// @return 作れなければ std::nullopt（タープを置かない。理由は Mesh が Error で出す）
    [[nodiscard]] std::optional<CampTarpVisuals> TryCreate(Engine::GraphicsDevice& device, const ValleyData& data, const WalkPosition& center);

    /// @brief 置く（布・柱・雨よけの箱）。
    /// @return 雨の音を替える雨よけの四角（WeatherEffects::SetShelter に渡す）
    WeatherEffects::Shelter Place(Engine::Scene& scene, const std::shared_ptr<Engine::Shader>& shader, const CampTarpVisuals& visuals);
} // namespace CampTarp
