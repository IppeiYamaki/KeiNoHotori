#include "Engine/Scene/Components/WaterSprayComponent.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Scene/Reflection/ComponentRegistration.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"

namespace Engine {
    namespace {
        constexpr float kDistanceDragMax = 300.0f; ///< 出す距離の欄のドラッグの上限

        /// @brief 出どころの値が使えるか。
        [[nodiscard]] bool IsValidSource(const WaterSpraySource& source) {
            return IsFinite(source.m_position) && IsFinite(source.m_velocity) && std::isfinite(source.m_spreadDegrees) && source.m_spreadDegrees >= 0.0f &&
                source.m_spreadDegrees <= 90.0f && std::isfinite(source.m_dropletRate) && source.m_dropletRate >= 0.0f && std::isfinite(source.m_cloudRate) &&
                source.m_cloudRate >= 0.0f && std::isfinite(source.m_foamRate) && source.m_foamRate >= 0.0f && std::isfinite(source.m_mistRate) &&
                source.m_mistRate >= 0.0f && std::isfinite(source.m_intensity) && source.m_intensity >= 0.0f && source.m_intensity <= 1.0f &&
                IsFinite(source.m_halfLine) && IsFinite(source.m_halfDepth);
        }
    } // namespace

    FallSprayScale ComputeFallSprayScale(float dropMeters) {
        constexpr float kGravity = 9.8f;
        const float drop = std::isfinite(dropMeters) ? std::max(dropMeters, 0.0f) : 0.0f;
        FallSprayScale scale;
        scale.m_height = std::clamp(drop / kFallSprayReferenceDrop, kFallSprayMinScale, kFallSprayMaxScale);
        scale.m_droplet = std::sqrt(scale.m_height);
        scale.m_cloud = std::pow(scale.m_height, 0.75f);
        scale.m_foam = std::sqrt(scale.m_droplet);
        scale.m_mist = scale.m_height;
        scale.m_upSpeed = std::clamp(kFallSprayUpSpeedRatio * std::sqrt(2.0f * kGravity * drop), kFallSprayMinUpSpeed, kFallSprayMaxUpSpeed);
        return scale;
    }

    WaterSprayComponent::WaterSprayComponent() = default;

    WaterSprayComponent::~WaterSprayComponent() = default;

    void WaterSprayComponent::Describe(TypeBuilder<WaterSprayComponent>& t) {
        ENGINE_PROPERTY(t, "amount", GetAmount, SetAmount).Label("量", "Amount").Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "maxDistance", GetMaxDistance, SetMaxDistance).Label("出す距離", "Max distance").MinExclusive(0.0).DragRange(1.0, kDistanceDragMax);
    }

    void WaterSprayComponent::SetSources(std::span<const WaterSpraySource> sources) {
        m_sources.clear();
        m_sources.reserve(sources.size());
        for (const WaterSpraySource& source : sources) {
            if (IsValidSource(source)) {
                m_sources.push_back(source);
            }
        }
    }

    void WaterSprayComponent::SetAmount(float amount) {
        const bool isValid = std::isfinite(amount) && amount >= 0.0f && amount <= 1.0f;
        ENGINE_ASSERT(isValid, "Water spray amount must be 0 to 1.");
        if (isValid) {
            m_amount = amount;
        }
    }

    void WaterSprayComponent::SetMaxDistance(float distance) {
        const bool isValid = std::isfinite(distance) && distance > 0.0f;
        ENGINE_ASSERT(isValid, "Water spray max distance must be above 0.");
        if (isValid) {
            m_maxDistance = distance;
        }
    }

    WaterSpraySourceData WaterSprayComponent::BuildSourceData(const WaterSpraySource& source, float amount, float maxDistance) {
        const float scale = std::clamp(source.m_intensity, 0.0f, 1.0f) * std::clamp(amount, 0.0f, 1.0f);
        WaterSpraySourceData data;
        data.m_position = source.m_position;
        data.m_velocity = source.m_velocity;
        data.m_spreadCos = std::cos(std::clamp(source.m_spreadDegrees, 0.0f, 90.0f) * std::numbers::pi_v<float> / 180.0f);
        data.m_rates = { source.m_dropletRate * scale, source.m_cloudRate * scale, source.m_foamRate * scale, source.m_mistRate * scale };
        data.m_halfLine = source.m_halfLine;
        data.m_halfDepth = source.m_halfDepth;
        data.m_maxDistance = maxDistance;
        data.m_cloudSizeScale = std::isfinite(source.m_cloudSizeScale) ? std::clamp(source.m_cloudSizeScale, kMinWaterSprayCloudSizeScale, kMaxWaterSprayCloudSizeScale) : 1.0f;
        return data;
    }

    void WaterSprayComponent::AppendRenderData(const Vector3& cameraPosition, std::vector<WaterSpraySourceData>& outSources) const {
        for (const WaterSpraySource& source : m_sources) {
            // 線への最短の距離で比べる（点なら出す所までの距離。長い線の端が近いのに外れないように）
            if (ComputeWaterSprayLineDistance(source.m_position, source.m_halfLine, cameraPosition) > m_maxDistance) {
                continue;
            }
            const WaterSpraySourceData data = BuildSourceData(source, m_amount, m_maxDistance);
            if (data.GetTotalRate() > 0.0f) {
                outSources.push_back(data);
            }
        }
    }

    ENGINE_REGISTER_COMPONENT(WaterSprayComponent, "Rendering");
} // namespace Engine
