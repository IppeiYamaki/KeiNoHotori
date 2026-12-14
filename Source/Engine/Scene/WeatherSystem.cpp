#include "Engine/Scene/WeatherSystem.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

#include "Engine/Scene/WetnessSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"

namespace Engine {
    namespace {
        /// @brief 有限なら 0〜1 に収めて書く（有限でなければ、アサートで止め、書かない）。
        void WriteUnitValue(float value, float& target, [[maybe_unused]] const char* message) {
            const bool isValid = std::isfinite(value);
            ENGINE_ASSERT(isValid, message);
            if (isValid) {
                target = std::clamp(value, 0.0f, 1.0f);
            }
        }

        /// @brief 上から見た円の中の強さ（中心から半径 - 縁の幅までは 1、半径で 0 へ、線形に落ちる）。
        [[nodiscard]] float ComputeAreaCoverage(const WeatherArea& area, const Vector3& worldPoint) {
            const float dx = worldPoint.x - area.m_center.x;
            const float dz = worldPoint.z - area.m_center.z;
            const float distance = std::sqrt(dx * dx + dz * dz);
            if (distance >= area.m_radius) {
                return 0.0f;
            }
            const float edge = std::min(area.m_edgeWidth, area.m_radius);
            if (edge <= 0.0f) {
                return 1.0f;
            }
            return std::clamp((area.m_radius - distance) / edge, 0.0f, 1.0f);
        }
    } // namespace

    void WeatherSystem::SetRainIntensity(float intensity) {
        WriteUnitValue(intensity, m_rainIntensity, "Rain intensity must be finite.");
        m_isDrivingWetness = true;
    }

    void WeatherSystem::SetSnowIntensity(float intensity) { WriteUnitValue(intensity, m_snowIntensity, "Snow intensity must be finite."); }

    void WeatherSystem::SetFogDensity(float density) {
        const bool isValid = std::isfinite(density);
        ENGINE_ASSERT(isValid, "Fog density must be finite.");
        if (isValid) {
            m_fogDensity = std::clamp(density, 0.0f, kMaxFogDensity);
        }
    }

    void WeatherSystem::SetFogBaseHeight(float height) {
        const bool isValid = std::isfinite(height);
        ENGINE_ASSERT(isValid, "Fog base height must be finite.");
        if (isValid) {
            m_fogBaseHeight = height;
        }
    }

    void WeatherSystem::SetFogHeightFalloff(float falloff) {
        const bool isValid = std::isfinite(falloff);
        ENGINE_ASSERT(isValid, "Fog height falloff must be finite.");
        if (isValid) {
            m_fogHeightFalloff = std::clamp(falloff, 0.001f, 10.0f);
        }
    }

    void WeatherSystem::SetFogTint(const Vector3& tint) {
        const bool isValid = IsFinite(tint) && tint.x >= 0.0f && tint.y >= 0.0f && tint.z >= 0.0f;
        ENGINE_ASSERT(isValid, "Fog tint must be finite and 0 or above.");
        if (isValid) {
            m_fogTint = tint;
        }
    }

    void WeatherSystem::SetFogMaxDistance(float distance) {
        const bool isValid = std::isfinite(distance) && distance >= 1.0f;
        ENGINE_ASSERT(isValid, "Fog max distance must be 1 or above.");
        if (isValid) {
            m_fogMaxDistance = distance;
        }
    }

    void WeatherSystem::SetWind(const Vector3& direction, float strength) {
        const bool isValid = IsFinite(direction) && std::isfinite(strength);
        ENGINE_ASSERT(isValid, "Wind direction and strength must be finite.");
        if (!isValid) {
            return;
        }
        // 向きは xz だけを使い、長さが 0 に近ければ前の向きのまま
        const float length = std::sqrt(direction.x * direction.x + direction.z * direction.z);
        if (length > 1.0e-4f) {
            m_windDirection = Vector3{ direction.x / length, 0.0f, direction.z / length };
        }
        m_windStrength = std::max(strength, 0.0f);
    }

    bool WeatherSystem::IsValidArea(const WeatherArea& area) {
        return IsFinite(area.m_center) && std::isfinite(area.m_radius) && area.m_radius > 0.0f && std::isfinite(area.m_edgeWidth) && area.m_edgeWidth >= 0.0f &&
            std::isfinite(area.m_intensity) && area.m_intensity >= 0.0f && area.m_intensity <= 1.0f &&
            (area.m_kind == WeatherAreaKind::Rain || area.m_kind == WeatherAreaKind::Snow) && std::isfinite(area.m_ceilingHeight);
    }

    WeatherAreaId WeatherSystem::AddArea(const WeatherArea& area) {
        const bool isValid = IsValidArea(area) && m_areas.size() < kMaxAreas;
        ENGINE_ASSERT(isValid, "Weather area must be valid and within kMaxAreas.");
        if (!isValid) {
            return 0;
        }
        const WeatherAreaId id = ++m_lastAreaId;
        m_areas.push_back(AreaEntry{ id, area });
        m_isDrivingWetness = m_isDrivingWetness || area.m_kind == WeatherAreaKind::Rain;
        return id;
    }

    void WeatherSystem::SetArea(WeatherAreaId id, const WeatherArea& area) {
        const auto found = std::ranges::find(m_areas, id, &AreaEntry::m_id);
        const bool isValid = id != 0 && found != m_areas.end() && IsValidArea(area);
        ENGINE_ASSERT(isValid, "Weather area id must be known and the area valid.");
        if (isValid) {
            found->m_area = area;
        }
    }

    void WeatherSystem::RemoveArea(WeatherAreaId id) {
        if (id != 0) {
            std::erase_if(m_areas, [id](const AreaEntry& entry) { return entry.m_id == id; });
        }
    }

    bool WeatherSystem::HasAreas(WeatherAreaKind kind) const {
        return std::ranges::any_of(m_areas, [kind](const AreaEntry& entry) { return entry.m_area.m_kind == kind; });
    }

    float WeatherSystem::GetIntensityAt(WeatherAreaKind kind, const Vector3& worldPoint) const {
        const float global = GetGlobalIntensity(kind);
        if (global <= 0.0f || !HasAreas(kind)) {
            return global;
        }
        float coverage = 0.0f;
        for (const AreaEntry& entry : m_areas) {
            if (entry.m_area.m_kind == kind) {
                coverage = std::max(coverage, entry.m_area.m_intensity * ComputeAreaCoverage(entry.m_area, worldPoint));
            }
        }
        return global * coverage;
    }

    float WeatherSystem::ComputeLightningCurve(float elapsed) {
        // 折れ線の山: (0, 1) (0.08, 1) (0.15, 0.15) (0.2, 0.8) (0.28, 0.8) (0.6, 0)
        constexpr std::array<float, 6> kTimes = { 0.0f, 0.08f, 0.15f, 0.2f, 0.28f, kLightningDuration };
        constexpr std::array<float, 6> kValues = { 1.0f, 1.0f, 0.15f, 0.8f, 0.8f, 0.0f };
        if (!(elapsed >= 0.0f) || elapsed >= kLightningDuration) {
            return 0.0f;
        }
        for (std::size_t i = 1; i < kTimes.size(); ++i) {
            if (elapsed <= kTimes[i]) {
                const float t = (elapsed - kTimes[i - 1]) / (kTimes[i] - kTimes[i - 1]);
                return kValues[i - 1] + (kValues[i] - kValues[i - 1]) * t;
            }
        }
        return 0.0f;
    }

    void WeatherSystem::BuildLightningBolt(const Vector3& groundPoint, std::uint32_t seed, std::array<Vector3, kLightningBoltPointCount>& outPoints) {
        // 乱数（xorshift）。種 0 は 1 に替える
        std::uint32_t state = seed != 0 ? seed : 1u;
        const auto next = [&state]() {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return static_cast<float>(state & 0xFFFFu) / 65535.0f * 2.0f - 1.0f;
        };
        constexpr std::size_t kLast = kLightningBoltPointCount - 1;
        float offsetX = 0.0f;
        float offsetZ = 0.0f;
        for (std::size_t i = 0; i <= kLast; ++i) {
            const float along = static_cast<float>(i) / static_cast<float>(kLast); // 0 が雲、1 が地面
            // ずれは前の点から歩かせ、両端（雲と地面）へ向けて縮める（真ん中ほど大きい）
            offsetX = std::clamp(offsetX + next() * kLightningBoltMaxOffset * 0.5f, -kLightningBoltMaxOffset, kLightningBoltMaxOffset);
            offsetZ = std::clamp(offsetZ + next() * kLightningBoltMaxOffset * 0.5f, -kLightningBoltMaxOffset, kLightningBoltMaxOffset);
            const float envelope = std::sin(along * 3.14159265f);
            outPoints[i] = Vector3(groundPoint.x + offsetX * envelope, groundPoint.y + kLightningBoltHeight * (1.0f - along), groundPoint.z + offsetZ * envelope);
        }
    }

    void WeatherSystem::TriggerLightning(const Vector3& groundPoint) {
        const bool isValid = IsFinite(groundPoint);
        ENGINE_ASSERT(isValid, "Lightning ground point must be finite.");
        if (!isValid) {
            return;
        }
        m_lightningGround = groundPoint;
        m_lightningElapsed = 0.0f;
        m_lightningSeed = m_lightningSeed * 1664525u + 1013904223u;
        m_isLightningActive = true;
    }

    float WeatherSystem::GetLightningFlash() const {
        if (!m_isLightningActive) {
            return 0.0f;
        }
        return ComputeLightningCurve(m_lightningElapsed) * (0.5f + 0.5f * m_rainIntensity);
    }

    void WeatherSystem::Update(float deltaTime, WetnessSystem& wetness) {
        // 雷を進める（kLightningDuration で終わる）
        if (m_isLightningActive) {
            m_lightningElapsed += std::max(deltaTime, 0.0f);
            if (m_lightningElapsed >= kLightningDuration) {
                m_isLightningActive = false;
            }
        }
        // 天気の雨を一度も書いていなければ、濡れの仕組みの雨の強さ（Game か Debug の窓が直に書いた値）に触れない
        if (!m_isDrivingWetness) {
            return;
        }
        // 全体の雨の強さと、雨の降る場所の列（場所の強さに全体の雨の強さを掛けた物）を渡す。場所がある間、濡れの仕組みは場所の円の中だけを濡らす（追加の問 5-1 の A）
        wetness.SetRainIntensity(m_rainIntensity);
        std::array<RainArea, kMaxAreas> rainAreas{};
        std::size_t count = 0;
        for (const AreaEntry& entry : m_areas) {
            if (entry.m_area.m_kind == WeatherAreaKind::Rain && count < rainAreas.size()) {
                rainAreas[count++] = RainArea{ entry.m_area.m_center, entry.m_area.m_radius, entry.m_area.m_edgeWidth, entry.m_area.m_intensity * m_rainIntensity };
            }
        }
        wetness.SetRainAreas(std::span<const RainArea>(rainAreas.data(), count));
    }
} // namespace Engine
