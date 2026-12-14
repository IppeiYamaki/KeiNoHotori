#include "Engine/Scene/Components/FireLightComponent.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Scene/Reflection/ComponentRegistration.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/ColorSpace.h"
#include "Engine/Utility/Math/FiniteChecks.h"

namespace Engine {
    namespace {
        constexpr float kIntensityDragMax = 20.0f; ///< 強さの欄のドラッグの上限
        constexpr float kRangeDragMax = 30.0f;     ///< 範囲の欄のドラッグの上限
    } // namespace

    FireLightComponent::FireLightComponent() = default;

    FireLightComponent::~FireLightComponent() = default;

    void FireLightComponent::Describe(TypeBuilder<FireLightComponent>& t) {
        ENGINE_PROPERTY(t, "intensity", GetIntensity, SetIntensity).Label("強さ", "Intensity").Min(0.0).DragRange(0.0, kIntensityDragMax);
        ENGINE_PROPERTY(t, "range", GetRange, SetRange).Label("範囲", "Range").MinExclusive(0.0).DragRange(0.1, kRangeDragMax);
        ENGINE_PROPERTY(t, "color", GetColor, SetColor).Label("色", "Color").Color();
        ENGINE_PROPERTY(t, "emberAmount", GetEmberAmount, SetEmberAmount).Label("火の粉の多さ", "Ember amount").Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "flicker", GetFlicker, SetFlicker).Label("ちらつき", "Flicker").Range(0.0, 1.0);
    }

    void FireLightComponent::BuildFireClusters(std::span<const Vector3> points, float cellSize, std::vector<FireCluster>& outClusters) {
        outClusters.clear();
        if (!(cellSize > 0.0f)) {
            return;
        }
        // 格子の番号（x, z）ごとに、点の和と数を数える（std::map なので、格子の番号の順）
        std::map<std::pair<long long, long long>, std::pair<Vector3, std::uint32_t>> cells;
        for (const Vector3& point : points) {
            const std::pair<long long, long long> key(static_cast<long long>(std::floor(point.x / cellSize)), static_cast<long long>(std::floor(point.z / cellSize)));
            auto& cell = cells[key];
            cell.first = cell.first + point;
            ++cell.second;
        }
        outClusters.reserve(cells.size());
        for (const auto& [key, cell] : cells) {
            outClusters.push_back(FireCluster{ cell.first / static_cast<float>(cell.second), cell.second });
        }
        std::stable_sort(outClusters.begin(), outClusters.end(), [](const FireCluster& a, const FireCluster& b) { return a.m_pointCount > b.m_pointCount; });
    }

    float FireLightComponent::ComputeFlicker(double time, std::uint32_t index, float flicker) {
        // 2 つの揺れを重ねた 0〜1 の値（まとまりごとに位相をずらす）
        const double phase = static_cast<double>(index);
        const double wave = 0.5 + 0.3 * std::sin(time * 7.3 + phase * 1.7) + 0.2 * std::sin(time * 13.1 + phase * 0.9);
        return 1.0f - std::clamp(flicker, 0.0f, 1.0f) * static_cast<float>(std::clamp(wave, 0.0, 1.0));
    }

    void FireLightComponent::SetBurningPoints(std::span<const Vector3> points) {
        m_points.clear();
        m_points.reserve(points.size());
        for (const Vector3& point : points) {
            if (IsFinite(point)) {
                m_points.push_back(point);
            }
        }
        BuildFireClusters(m_points, kClusterCellSize, m_clusters);
    }

    void FireLightComponent::SetIntensity(float intensity) {
        const bool isValid = std::isfinite(intensity) && intensity >= 0.0f;
        ENGINE_ASSERT(isValid, "Fire light intensity must be 0 or above.");
        if (isValid) {
            m_intensity = intensity;
        }
    }

    void FireLightComponent::SetRange(float range) {
        const bool isValid = std::isfinite(range) && range > 0.0f;
        ENGINE_ASSERT(isValid, "Fire light range must be above 0.");
        if (isValid) {
            m_range = range;
        }
    }

    void FireLightComponent::SetColor(const Vector3& color) {
        const bool isValid = IsFinite(color) && color.x >= 0.0f && color.y >= 0.0f && color.z >= 0.0f;
        ENGINE_ASSERT(isValid, "Fire light color must be finite and 0 or above.");
        if (isValid) {
            m_color = color;
        }
    }

    void FireLightComponent::SetEmberAmount(float amount) {
        const bool isValid = std::isfinite(amount) && amount >= 0.0f && amount <= 1.0f;
        ENGINE_ASSERT(isValid, "Fire ember amount must be 0 to 1.");
        if (isValid) {
            m_emberAmount = amount;
        }
    }

    void FireLightComponent::SetFlicker(float flicker) {
        const bool isValid = std::isfinite(flicker) && flicker >= 0.0f && flicker <= 1.0f;
        ENGINE_ASSERT(isValid, "Fire flicker must be 0 to 1.");
        if (isValid) {
            m_flicker = flicker;
        }
    }

    void FireLightComponent::AppendRenderData(double time, std::vector<PunctualLightData>& outLights, std::vector<FireEmberSource>& outEmbers) const {
        const Vector3 color = ToShaderColor(m_color);
        const std::size_t lightCount = std::min(m_clusters.size(), kMaxLights);
        for (std::size_t i = 0; i < lightCount; ++i) {
            const FireCluster& cluster = m_clusters[i];
            const float strength = m_intensity * std::sqrt(static_cast<float>(cluster.m_pointCount)) * ComputeFlicker(time, static_cast<std::uint32_t>(i), m_flicker);
            if (strength <= 0.0f) {
                continue;
            }
            PunctualLightData light;
            light.m_position = cluster.m_center + Vector3(0.0f, kLightLift, 0.0f);
            light.m_color = color * strength;
            light.m_range = m_range;
            outLights.push_back(light);
        }
        if (m_emberAmount <= 0.0f) {
            return;
        }
        const std::size_t emberCount = std::min(m_clusters.size(), kMaxEmberSources);
        for (std::size_t i = 0; i < emberCount; ++i) {
            const FireCluster& cluster = m_clusters[i];
            const float rate = std::min(kEmbersPerPoint * static_cast<float>(cluster.m_pointCount), kMaxEmbersPerCluster) * m_emberAmount;
            outEmbers.push_back(FireEmberSource{ cluster.m_center, kClusterCellSize * 0.5f, rate });
        }
    }

    ENGINE_REGISTER_COMPONENT(FireLightComponent, "Rendering");
} // namespace Engine
