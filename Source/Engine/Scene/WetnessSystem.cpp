#include "Engine/Scene/WetnessSystem.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "Engine/Scene/Components/Wetness.h"
#include "Engine/Scene/Components/WetnessVolume.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"

namespace Engine {
    float ComputeRainAreaCoverage(const RainArea& area, const Vector3& worldPoint) {
        const float dx = worldPoint.x - area.m_center.x;
        const float dz = worldPoint.z - area.m_center.z;
        const float distance = std::sqrt(dx * dx + dz * dz);
        if (!(distance < area.m_radius)) {
            return 0.0f;
        }
        const float edge = std::min(area.m_edgeWidth, area.m_radius);
        return edge > 0.0f ? std::clamp((area.m_radius - distance) / edge, 0.0f, 1.0f) : 1.0f;
    }

    void WetnessSystem::SetRainAreas(std::span<const RainArea> areas) {
        const bool isValid = areas.size() <= kMaxRainAreas && std::ranges::all_of(areas, [](const RainArea& area) {
            return IsFinite(area.m_center) && std::isfinite(area.m_radius) && area.m_radius > 0.0f && std::isfinite(area.m_edgeWidth) && area.m_edgeWidth >= 0.0f &&
                std::isfinite(area.m_intensity) && area.m_intensity >= 0.0f && area.m_intensity <= 1.0f;
        });
        ENGINE_ASSERT(isValid, "Rain areas must be valid and within kMaxRainAreas.");
        if (isValid) {
            m_rainAreas.assign(areas.begin(), areas.end());
        }
    }

    float WetnessSystem::GetRainIntensityAt(const Vector3& worldPoint) const {
        if (m_rainAreas.empty()) {
            return m_rainIntensity;
        }
        float intensity = 0.0f;
        for (const RainArea& area : m_rainAreas) {
            intensity = std::max(intensity, area.m_intensity * ComputeRainAreaCoverage(area, worldPoint));
        }
        return intensity;
    }

    void WetnessSystem::SetRainIntensity(float intensity) {
        const bool isValid = std::isfinite(intensity);
        ENGINE_ASSERT(isValid, "Rain intensity must be finite.");
        if (isValid) {
            m_rainIntensity = std::clamp(intensity, 0.0f, 1.0f);
        }
    }

    std::size_t WetnessSystem::AddWetnessAt(const Vector3& center, float radius, float amount) {
        const bool isValid = IsFinite(center) && std::isfinite(radius) && radius >= 0.0f && std::isfinite(amount);
        ENGINE_ASSERT(isValid, "Splash center, radius (0 or above) and amount must be finite.");
        if (!isValid) {
            return 0;
        }
        std::size_t count = 0;
        // 原点が半径の中の物は、物の濡れに足す（数に入れる）。流れが on の物は、半径の中の頂点にも足す（Wetness::ReceiveSplash）
        for (Wetness* wetness : m_wetnesses) {
            if (wetness->ReceiveSplash(center, radius, amount)) {
                ++count;
            }
        }
        // 聞く口は、呼ぶ間に足し外しされても崩れないよう、写しを回す
        const std::vector<SplashEntry> listeners = m_splashListeners;
        for (const SplashEntry& entry : listeners) {
            entry.m_listener(center, radius, amount);
        }
        return count;
    }

    std::size_t WetnessSystem::ApplyDripHits() {
        if (m_dripHits->m_hits.empty()) {
            return 0;
        }
        // 濡らす間に入れ物へ足されても崩れないよう、先に取り出す
        const std::vector<Vector4> hits = std::move(m_dripHits->m_hits);
        m_dripHits->m_hits.clear();
        std::size_t count = 0;
        for (const Vector4& hit : hits) {
            const Vector3 center(hit.x, hit.y, hit.z);
            if (IsFinite(center) && std::isfinite(hit.w)) {
                static_cast<void>(AddWetnessAt(center, kDripHitRadius, hit.w));
                ++count;
            }
        }
        return count;
    }

    WaterSurfaceId WetnessSystem::AddWaterSurface(WaterHeightQuery query) {
        const bool isValid = static_cast<bool>(query);
        ENGINE_ASSERT(isValid, "Water height query is empty.");
        if (!isValid) {
            return 0;
        }
        const WaterSurfaceId id = ++m_lastWaterSurfaceId;
        m_waterSurfaces.push_back(WaterSurface{ id, std::move(query) });
        return id;
    }

    SplashListenerId WetnessSystem::AddSplashListener(SplashListener listener) {
        const bool isValid = static_cast<bool>(listener);
        ENGINE_ASSERT(isValid, "Splash listener is empty.");
        if (!isValid) {
            return 0;
        }
        const SplashListenerId id = ++m_lastSplashListenerId;
        m_splashListeners.push_back(SplashEntry{ id, std::move(listener) });
        return id;
    }

    void WetnessSystem::RemoveSplashListener(SplashListenerId id) {
        std::erase_if(m_splashListeners, [id](const SplashEntry& entry) { return entry.m_id == id; });
    }

    void WetnessSystem::RemoveWaterSurface(WaterSurfaceId id) {
        std::erase_if(m_waterSurfaces, [id](const WaterSurface& surface) { return surface.m_id == id; });
    }

    std::optional<float> WetnessSystem::FindWaterHeight(const Vector3& worldPoint) const {
        std::optional<float> highest;
        for (const WaterSurface& surface : m_waterSurfaces) {
            const std::optional<float> height = surface.m_query(worldPoint);
            if (height && std::isfinite(*height) && (!highest || *height > *highest)) {
                highest = *height;
            }
        }
        return highest;
    }

    bool WetnessSystem::IsRainSheltered(const Vector3& worldPoint) const {
        return std::ranges::any_of(m_volumes, [&](const WetnessVolume* volume) { return volume->GetMode() == WetnessVolumeMode::RainShelter && volume->Contains(worldPoint); });
    }

    float WetnessSystem::SumVolumeWettingRate(const Vector3& worldPoint) const {
        float rate = 0.0f;
        for (const WetnessVolume* volume : m_volumes) {
            if (volume->GetMode() == WetnessVolumeMode::Wet && volume->Contains(worldPoint)) {
                rate += volume->GetWettingRate();
            }
        }
        return rate;
    }

    void WetnessSystem::RegisterWetness(Wetness* wetness) {
        if (wetness != nullptr && std::ranges::find(m_wetnesses, wetness) == m_wetnesses.end()) {
            m_wetnesses.push_back(wetness);
        }
    }

    void WetnessSystem::UnregisterWetness(Wetness* wetness) { std::erase(m_wetnesses, wetness); }

    void WetnessSystem::RegisterVolume(const WetnessVolume* volume) {
        if (volume != nullptr && std::ranges::find(m_volumes, volume) == m_volumes.end()) {
            m_volumes.push_back(volume);
        }
    }

    void WetnessSystem::UnregisterVolume(const WetnessVolume* volume) { std::erase(m_volumes, volume); }
} // namespace Engine
