#include "Engine/Scene/Components/SkyComponent.h"

#include <cmath>
#include <numbers>

#include "Engine/Render/AtmosphereParameters.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Utility/Assert.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

namespace {
    /// @brief インスペクターのドラッグの速さ（範囲は、セッターのアサートに当たらない SkyComponent の範囲に収める）。
    constexpr float kSunSizeDragSpeed = 0.001f;
    constexpr float kSunSizeConvergenceDragSpeed = 0.05f;
    constexpr float kAtmosphereThicknessDragSpeed = 0.01f;
    constexpr float kExposureDragSpeed = 0.01f;
    constexpr float kEnvironmentIntensityDragSpeed = 0.01f;
    constexpr float kAtmosphereScaleDragSpeed = 0.01f;
    constexpr float kAngleDragSpeed = 0.5f;
    constexpr float kPlanetRadiusDragSpeed = 10.0f;
    constexpr float kHazeDistanceScaleDragSpeed = 0.1f;
    constexpr float kCloudDragSpeed = 0.01f;
    constexpr float kCloudHeightDragSpeed = 10.0f;
    constexpr float kCloudScaleDragSpeed = 0.1f;
    constexpr float kWindSpeedDragSpeed = 0.1f;
} // namespace

namespace Engine {
    namespace {
        /// @brief 有限で、最小〜最大に入るか。
        [[nodiscard]] bool IsFiniteInRange(float value, float minValue, float maxValue) { return std::isfinite(value) && value >= minValue && value <= maxValue; }
    } // namespace

    SkyComponent::SkyComponent() = default;

    SkyComponent::~SkyComponent() = default;

    void SkyComponent::SetSunSize(float sunSize) {
        const bool isUsable = IsFiniteInRange(sunSize, 0.0f, kMaxSunSize);
        ENGINE_ASSERT(isUsable, "A sky sun size must be finite and within [0, kMaxSunSize].");
        if (!isUsable) {
            return;
        }
        m_sunSize = sunSize;
    }

    void SkyComponent::SetSunSizeConvergence(float convergence) {
        const bool isUsable = IsFiniteInRange(convergence, kMinSunSizeConvergence, kMaxSunSizeConvergence);
        ENGINE_ASSERT(isUsable, "A sky sun size convergence must be finite and within [kMinSunSizeConvergence, kMaxSunSizeConvergence].");
        if (!isUsable) {
            return;
        }
        m_sunSizeConvergence = convergence;
    }

    void SkyComponent::SetAtmosphereThickness(float thickness) {
        const bool isUsable = IsFiniteInRange(thickness, 0.0f, kMaxAtmosphereThickness);
        ENGINE_ASSERT(isUsable, "A sky atmosphere thickness must be finite and within [0, kMaxAtmosphereThickness].");
        if (!isUsable) {
            return;
        }
        m_atmosphereThickness = thickness;
    }

    void SkyComponent::SetSkyTint(const Vector3& tint) {
        const bool isUsable = IsFiniteInRange(tint.x, 0.0f, 1.0f) && IsFiniteInRange(tint.y, 0.0f, 1.0f) && IsFiniteInRange(tint.z, 0.0f, 1.0f);
        ENGINE_ASSERT(isUsable, "A sky tint must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_skyTint = tint;
    }

    void SkyComponent::SetGroundColor(const Vector3& groundColor) {
        const bool isUsable = std::isfinite(groundColor.x) && std::isfinite(groundColor.y) && std::isfinite(groundColor.z) && groundColor.x >= 0.0f && groundColor.y >= 0.0f && groundColor.z >= 0.0f;
        ENGINE_ASSERT(isUsable, "A sky ground color must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        m_groundColor = groundColor;
    }

    void SkyComponent::SetExposure(float exposure) {
        const bool isUsable = IsFiniteInRange(exposure, 0.0f, kMaxExposure);
        ENGINE_ASSERT(isUsable, "A sky exposure must be finite and within [0, kMaxExposure].");
        if (!isUsable) {
            return;
        }
        m_exposure = exposure;
    }

    void SkyComponent::SetEnvironmentIntensity(float intensity) {
        const bool isUsable = IsFiniteInRange(intensity, 0.0f, kMaxEnvironmentIntensity);
        ENGINE_ASSERT(isUsable, "An environment intensity must be finite and within [0, kMaxEnvironmentIntensity].");
        if (!isUsable) {
            return;
        }
        m_environmentIntensity = intensity;
    }

    void SkyComponent::SetAtmosphereRayleighScale(float scale) {
        const bool isUsable = IsFiniteInRange(scale, 0.0f, kMaxAtmosphereScale);
        ENGINE_ASSERT(isUsable, "An atmosphere Rayleigh scale must be finite and within [0, kMaxAtmosphereScale].");
        if (!isUsable) {
            return;
        }
        m_atmosphereRayleighScale = scale;
    }

    void SkyComponent::SetAtmosphereMieScale(float scale) {
        const bool isUsable = IsFiniteInRange(scale, 0.0f, kMaxAtmosphereScale);
        ENGINE_ASSERT(isUsable, "An atmosphere Mie scale must be finite and within [0, kMaxAtmosphereScale].");
        if (!isUsable) {
            return;
        }
        m_atmosphereMieScale = scale;
    }

    void SkyComponent::SetAtmosphereOzoneScale(float scale) {
        const bool isUsable = IsFiniteInRange(scale, 0.0f, kMaxAtmosphereScale);
        ENGINE_ASSERT(isUsable, "An atmosphere ozone scale must be finite and within [0, kMaxAtmosphereScale].");
        if (!isUsable) {
            return;
        }
        m_atmosphereOzoneScale = scale;
    }

    void SkyComponent::SetPlanetRadius(float radius) {
        const bool isUsable = IsFiniteInRange(radius, kMinPlanetRadius, kMaxPlanetRadius);
        ENGINE_ASSERT(isUsable, "A planet radius must be finite and within [kMinPlanetRadius, kMaxPlanetRadius].");
        if (!isUsable) {
            return;
        }
        m_planetRadius = radius;
    }

    void SkyComponent::SetSunElevation(float degrees) {
        const bool isUsable = IsFiniteInRange(degrees, -kMaxElevation, kMaxElevation);
        ENGINE_ASSERT(isUsable, "A sun elevation must be finite and within [-90, 90] degrees.");
        if (!isUsable) {
            return;
        }
        m_sunElevation = degrees;
    }

    void SkyComponent::SetSunAzimuth(float degrees) {
        const bool isUsable = IsFiniteInRange(degrees, 0.0f, kMaxAzimuth);
        ENGINE_ASSERT(isUsable, "A sun azimuth must be finite and within [0, 360] degrees.");
        if (!isUsable) {
            return;
        }
        m_sunAzimuth = degrees;
    }

    void SkyComponent::SetMoonElevation(float degrees) {
        const bool isUsable = IsFiniteInRange(degrees, -kMaxElevation, kMaxElevation);
        ENGINE_ASSERT(isUsable, "A moon elevation must be finite and within [-90, 90] degrees.");
        if (!isUsable) {
            return;
        }
        m_moonElevation = degrees;
    }

    void SkyComponent::SetMoonAzimuth(float degrees) {
        const bool isUsable = IsFiniteInRange(degrees, 0.0f, kMaxAzimuth);
        ENGINE_ASSERT(isUsable, "A moon azimuth must be finite and within [0, 360] degrees.");
        if (!isUsable) {
            return;
        }
        m_moonAzimuth = degrees;
    }

    void SkyComponent::SetMoonIntensity(float intensity) {
        const bool isUsable = IsFiniteInRange(intensity, 0.0f, kMaxCelestialIntensity);
        ENGINE_ASSERT(isUsable, "A moon intensity must be finite and within [0, kMaxCelestialIntensity].");
        if (!isUsable) {
            return;
        }
        m_moonIntensity = intensity;
    }

    void SkyComponent::SetStarIntensity(float intensity) {
        const bool isUsable = IsFiniteInRange(intensity, 0.0f, kMaxCelestialIntensity);
        ENGINE_ASSERT(isUsable, "A star intensity must be finite and within [0, kMaxCelestialIntensity].");
        if (!isUsable) {
            return;
        }
        m_starIntensity = intensity;
    }

    void SkyComponent::SetStarRotation(float degrees) {
        const bool isUsable = IsFiniteInRange(degrees, 0.0f, kMaxAzimuth);
        ENGINE_ASSERT(isUsable, "A star rotation must be finite and within [0, 360] degrees.");
        if (!isUsable) {
            return;
        }
        m_starRotation = degrees;
    }

    void SkyComponent::SetHazeDistanceScale(float scale) {
        const bool isUsable = IsFiniteInRange(scale, 0.0f, kMaxHazeDistanceScale);
        ENGINE_ASSERT(isUsable, "A haze distance scale must be finite and within [0, kMaxHazeDistanceScale].");
        if (!isUsable) {
            return;
        }
        m_hazeDistanceScale = scale;
    }

    void SkyComponent::SetCloudCoverage(float coverage) {
        const bool isUsable = IsFiniteInRange(coverage, 0.0f, kMaxCloudCoverage);
        ENGINE_ASSERT(isUsable, "A cloud coverage must be finite and within [0, kMaxCloudCoverage].");
        if (!isUsable) {
            return;
        }
        m_cloudCoverage = coverage;
    }

    void SkyComponent::SetCloudLayerDepth(float depthKm) {
        const bool isUsable = IsFiniteInRange(depthKm, kMinCloudLayerDepth, kMaxCloudLayerDepth);
        ENGINE_ASSERT(isUsable, "A cloud layer depth must be finite and within [kMinCloudLayerDepth, kMaxCloudLayerDepth].");
        if (!isUsable) {
            return;
        }
        m_cloudLayerDepth = depthKm;
    }

    void SkyComponent::SetCloudHeight(float height) {
        const bool isUsable = IsFiniteInRange(height, kMinCloudHeight, kMaxCloudHeight);
        ENGINE_ASSERT(isUsable, "A cloud height must be finite and within [kMinCloudHeight, kMaxCloudHeight].");
        if (!isUsable) {
            return;
        }
        m_cloudHeight = height;
    }

    void SkyComponent::SetCloudThickness(float thickness) {
        const bool isUsable = IsFiniteInRange(thickness, 0.0f, kMaxCloudThickness);
        ENGINE_ASSERT(isUsable, "A cloud thickness must be finite and within [0, kMaxCloudThickness].");
        if (!isUsable) {
            return;
        }
        m_cloudThickness = thickness;
    }

    void SkyComponent::SetCloudScale(float scale) {
        const bool isUsable = IsFiniteInRange(scale, kMinCloudScale, kMaxCloudScale);
        ENGINE_ASSERT(isUsable, "A cloud scale must be finite and within [kMinCloudScale, kMaxCloudScale].");
        if (!isUsable) {
            return;
        }
        m_cloudScale = scale;
        // ずれは模様の幅で巻き戻して持つので、幅が変わったら入れ直す
        m_cloudOffsetX = std::fmod(m_cloudOffsetX, m_cloudScale);
        m_cloudOffsetZ = std::fmod(m_cloudOffsetZ, m_cloudScale);
        const double period = static_cast<double>(m_cloudScale) * SkySettings::kVolumetricCloudPeriod;
        m_volumetricCloudOffsetX = std::fmod(m_volumetricCloudOffsetX, period);
        m_volumetricCloudOffsetZ = std::fmod(m_volumetricCloudOffsetZ, period);
    }

    void SkyComponent::SetWindDirection(float degrees) {
        const bool isUsable = IsFiniteInRange(degrees, 0.0f, kMaxAzimuth);
        ENGINE_ASSERT(isUsable, "A wind direction must be finite and within [0, 360] degrees.");
        if (!isUsable) {
            return;
        }
        m_windDirection = degrees;
    }

    void SkyComponent::SetWindSpeed(float speed) {
        const bool isUsable = IsFiniteInRange(speed, 0.0f, kMaxWindSpeed);
        ENGINE_ASSERT(isUsable, "A wind speed must be finite and within [0, kMaxWindSpeed].");
        if (!isUsable) {
            return;
        }
        m_windSpeed = speed;
    }

    void SkyComponent::SetCloudShadowStrength(float strength) {
        const bool isUsable = IsFiniteInRange(strength, 0.0f, 1.0f);
        ENGINE_ASSERT(isUsable, "A cloud shadow strength must be finite and within [0, 1].");
        if (!isUsable) {
            return;
        }
        m_cloudShadowStrength = strength;
    }

    void SkyComponent::Update(float deltaTime) {
        if (m_cloudCoverage <= 0.0f || m_windSpeed <= 0.0f || !std::isfinite(deltaTime) || deltaTime <= 0.0f) {
            return;
        }
        // 風の向きへ流す（km）。模様は幅ごとに繰り返すので、ずれを幅で巻き戻して、float の桁が落ちないようにする
        const float radians = m_windDirection * (std::numbers::pi_v<float> / 180.0f);
        const float distanceKm = m_windSpeed * deltaTime * kAtmosphereWorldUnitToKm;
        const auto wrap = [this](float value) {
            const float wrapped = std::fmod(value, m_cloudScale);
            return wrapped < 0.0f ? wrapped + m_cloudScale : wrapped;
        };
        m_cloudOffsetX = wrap(m_cloudOffsetX + std::sin(radians) * distanceKm);
        m_cloudOffsetZ = wrap(m_cloudOffsetZ + std::cos(radians) * distanceKm);
        // 体積の雲の巻き戻す幅は模様の幅の 32 倍で、float では 1 フレームの動きが丸めで変わるので、別に double で足す（体積の雲が off の間も進めて、on にした時に飛ばないようにする）
        const double period = static_cast<double>(m_cloudScale) * SkySettings::kVolumetricCloudPeriod;
        const auto wrapVolumetric = [period](double value) {
            const double wrapped = std::fmod(value, period);
            return wrapped < 0.0 ? wrapped + period : wrapped;
        };
        const double volumetricRadians = static_cast<double>(m_windDirection) * (std::numbers::pi / 180.0);
        const double volumetricDistanceKm = static_cast<double>(m_windSpeed) * deltaTime * kAtmosphereWorldUnitToKm;
        m_volumetricCloudOffsetX = wrapVolumetric(m_volumetricCloudOffsetX + std::sin(volumetricRadians) * volumetricDistanceKm);
        m_volumetricCloudOffsetZ = wrapVolumetric(m_volumetricCloudOffsetZ + std::cos(volumetricRadians) * volumetricDistanceKm);
    }

    SkySettings SkyComponent::BuildSkySettings() const {
        SkySettings settings;
        settings.m_isEnabled = true;
        settings.m_sunSize = m_sunSize;
        settings.m_sunSizeConvergence = m_sunSizeConvergence;
        settings.m_atmosphereThickness = m_atmosphereThickness;
        settings.m_skyTint = m_skyTint;
        settings.m_groundColor = m_groundColor;
        settings.m_exposure = m_exposure;
        settings.m_isEnvironmentLightingEnabled = m_isEnvironmentLightingEnabled;
        settings.m_environmentIntensity = m_environmentIntensity;
        settings.m_atmosphereRayleighScale = m_atmosphereRayleighScale;
        settings.m_atmosphereMieScale = m_atmosphereMieScale;
        settings.m_atmosphereOzoneScale = m_atmosphereOzoneScale;
        settings.m_planetRadius = m_planetRadius;
        settings.m_hasSunDirection = m_hasSunDirection;
        settings.m_sunDirection = MakeSkyDirection(m_sunElevation, m_sunAzimuth);
        settings.m_isMoonEnabled = m_isMoonEnabled;
        settings.m_moonDirection = MakeSkyDirection(m_moonElevation, m_moonAzimuth);
        settings.m_moonIntensity = m_moonIntensity;
        settings.m_starIntensity = m_starIntensity;
        settings.m_starRotation = m_starRotation * (std::numbers::pi_v<float> / 180.0f);
        settings.m_hazeDistanceScale = m_hazeDistanceScale;
        settings.m_areVolumetricCloudsEnabled = m_areVolumetricCloudsEnabled;
        settings.m_isStormCloudEnabled = m_isStormCloudEnabled;
        settings.m_cloudLayerDepth = m_cloudLayerDepth;
        settings.m_cloudCoverage = m_cloudCoverage;
        settings.m_cloudHeight = m_cloudHeight;
        settings.m_cloudThickness = m_cloudThickness;
        settings.m_cloudScale = m_cloudScale;
        settings.m_cloudOffsetX = m_cloudOffsetX;
        settings.m_cloudOffsetZ = m_cloudOffsetZ;
        settings.m_volumetricCloudOffsetX = m_volumetricCloudOffsetX;
        settings.m_volumetricCloudOffsetZ = m_volumetricCloudOffsetZ;
        settings.m_cloudShadowStrength = m_cloudShadowStrength;
        return settings;
    }

    void SkyComponent::Describe(TypeBuilder<SkyComponent>& t) {
        // 範囲は、セッターのアサートに当たらない SkyComponent の範囲に収める（前のインスペクターの欄と同じ）
        ENGINE_PROPERTY(t, "sunSize", GetSunSize, SetSunSize).Label("太陽の大きさ", "Sun size").Speed(kSunSizeDragSpeed).Range(0.0, kMaxSunSize);
        ENGINE_PROPERTY(t, "sunSizeConvergence", GetSunSizeConvergence, SetSunSizeConvergence)
            .Label("太陽の集まり", "Sun size convergence")
            .Speed(kSunSizeConvergenceDragSpeed)
            .Range(kMinSunSizeConvergence, kMaxSunSizeConvergence);
        ENGINE_PROPERTY(t, "atmosphereThickness", GetAtmosphereThickness, SetAtmosphereThickness)
            .Label("大気の厚さ", "Atmosphere thickness")
            .Speed(kAtmosphereThicknessDragSpeed)
            .Range(0.0, kMaxAtmosphereThickness);
        // 色の欄は 0〜1 に収める（色味のセッターの範囲と同じ。地面の色は 1 を超える値をコードとファイルでだけ置ける）
        ENGINE_PROPERTY(t, "skyTint", GetSkyTint, SetSkyTint).Label("空の色味", "Sky tint").Color();
        ENGINE_PROPERTY(t, "groundColor", GetGroundColor, SetGroundColor).Label("地面の色", "Ground color").Color();
        ENGINE_PROPERTY(t, "exposure", GetExposure, SetExposure).Label("空の露出", "Sky exposure").Speed(kExposureDragSpeed).Range(0.0, kMaxExposure);
        // 空から作る環境の光（9e1c）。強さの欄は、環境の光が on のときだけ出す（保存はいつもする）
        ENGINE_PROPERTY(t, "environmentLighting", IsEnvironmentLightingEnabled, SetEnvironmentLightingEnabled).Label("環境の光（空から作る）", "Environment lighting");
        ENGINE_PROPERTY(t, "environmentIntensity", GetEnvironmentIntensity, SetEnvironmentIntensity)
            .Label("環境の光の強さ", "Environment intensity")
            .Speed(kEnvironmentIntensityDragSpeed)
            .Range(0.0, kMaxEnvironmentIntensity)
            .VisibleIf([](const SkyComponent& sky) { return sky.IsEnvironmentLightingEnabled(); });
        // 大気の表の倍率（9e2w の a③）。a⑥ で新しい空の on と off の欄（前の保存の名前 "physicalAtmosphere"）を消した（前のファイルのその欄は、知らない欄として飛ばす）
        ENGINE_PROPERTY(t, "atmosphereRayleigh", GetAtmosphereRayleighScale, SetAtmosphereRayleighScale)
            .Label("Rayleigh の倍率", "Rayleigh scale")
            .Speed(kAtmosphereScaleDragSpeed)
            .Range(0.0, kMaxAtmosphereScale);
        ENGINE_PROPERTY(t, "atmosphereMie", GetAtmosphereMieScale, SetAtmosphereMieScale)
            .Label("Mie の倍率", "Mie scale")
            .Speed(kAtmosphereScaleDragSpeed)
            .Range(0.0, kMaxAtmosphereScale);
        ENGINE_PROPERTY(t, "atmosphereOzone", GetAtmosphereOzoneScale, SetAtmosphereOzoneScale)
            .Label("オゾンの倍率", "Ozone scale")
            .Speed(kAtmosphereScaleDragSpeed)
            .Range(0.0, kMaxAtmosphereScale);
        // 太陽・月・星（9e2w の a④）。向きと月の値は、その印が on のときだけ出す（保存はいつもする）
        const auto isSunDirectionOn = [](const SkyComponent& sky) { return sky.IsSunDirectionOverrideEnabled(); };
        const auto isMoonOn = [](const SkyComponent& sky) { return sky.IsMoonEnabled(); };
        ENGINE_PROPERTY(t, "planetRadius", GetPlanetRadius, SetPlanetRadius).Label("惑星の半径（km）", "Planet radius (km)").Speed(kPlanetRadiusDragSpeed).Range(kMinPlanetRadius, kMaxPlanetRadius);
        ENGINE_PROPERTY(t, "sunDirectionOverride", IsSunDirectionOverrideEnabled, SetSunDirectionOverrideEnabled).Label("太陽の向きを決める", "Override sun direction");
        ENGINE_PROPERTY(t, "sunElevation", GetSunElevation, SetSunElevation).Label("太陽の高さ（度）", "Sun elevation").Speed(kAngleDragSpeed).Range(-kMaxElevation, kMaxElevation).VisibleIf(isSunDirectionOn);
        ENGINE_PROPERTY(t, "sunAzimuth", GetSunAzimuth, SetSunAzimuth).Label("太陽の方位（度）", "Sun azimuth").Speed(kAngleDragSpeed).Range(0.0, kMaxAzimuth).VisibleIf(isSunDirectionOn);
        ENGINE_PROPERTY(t, "moonEnabled", IsMoonEnabled, SetMoonEnabled).Label("月を出す", "Moon");
        ENGINE_PROPERTY(t, "moonElevation", GetMoonElevation, SetMoonElevation).Label("月の高さ（度）", "Moon elevation").Speed(kAngleDragSpeed).Range(-kMaxElevation, kMaxElevation).VisibleIf(isMoonOn);
        ENGINE_PROPERTY(t, "moonAzimuth", GetMoonAzimuth, SetMoonAzimuth).Label("月の方位（度）", "Moon azimuth").Speed(kAngleDragSpeed).Range(0.0, kMaxAzimuth).VisibleIf(isMoonOn);
        ENGINE_PROPERTY(t, "moonIntensity", GetMoonIntensity, SetMoonIntensity).Label("月の明るさ", "Moon intensity").Speed(kAtmosphereScaleDragSpeed).Range(0.0, kMaxCelestialIntensity).VisibleIf(isMoonOn);
        ENGINE_PROPERTY(t, "starIntensity", GetStarIntensity, SetStarIntensity).Label("星の明るさ", "Star intensity").Speed(kAtmosphereScaleDragSpeed).Range(0.0, kMaxCelestialIntensity);
        ENGINE_PROPERTY(t, "starRotation", GetStarRotation, SetStarRotation).Label("星の回り（度）", "Star rotation").Speed(kAngleDragSpeed).Range(0.0, kMaxAzimuth);
        // 霞の距離の倍率（9e2w の a⑤）
        ENGINE_PROPERTY(t, "hazeDistanceScale", GetHazeDistanceScale, SetHazeDistanceScale)
            .Label("霞の距離の倍率", "Haze distance scale")
            .Speed(kHazeDistanceScaleDragSpeed)
            .Range(0.0, kMaxHazeDistanceScale);
        // 雲の層（9e2w の b）。量のほかの欄は、雲の量が 0 より大きいときだけ出す（保存はいつもする）
        const auto hasClouds = [](const SkyComponent& sky) { return sky.GetCloudCoverage() > 0.0f; };
        ENGINE_PROPERTY(t, "cloudCoverage", GetCloudCoverage, SetCloudCoverage).Label("雲の量", "Cloud coverage").Speed(kCloudDragSpeed).Range(0.0, kMaxCloudCoverage);
        ENGINE_PROPERTY(t, "volumetricClouds", AreVolumetricCloudsEnabled, SetVolumetricCloudsEnabled).Label("体積の雲", "Volumetric clouds").VisibleIf(hasClouds);
        const auto hasVolume = [](const SkyComponent& sky) { return sky.GetCloudCoverage() > 0.0f && sky.AreVolumetricCloudsEnabled(); };
        ENGINE_PROPERTY(t, "stormCloud", IsStormCloudEnabled, SetStormCloudEnabled).Label("積乱雲", "Storm cloud").VisibleIf(hasVolume);
        ENGINE_PROPERTY(t, "cloudLayerDepth", GetCloudLayerDepth, SetCloudLayerDepth).Label("雲層の厚み（km）", "Cloud layer depth (km)").Speed(0.05f).Range(kMinCloudLayerDepth, kMaxCloudLayerDepth).VisibleIf(hasVolume);
        ENGINE_PROPERTY(t, "cloudHeight", GetCloudHeight, SetCloudHeight).Label("雲の高さ（m）", "Cloud height (m)").Speed(kCloudHeightDragSpeed).Range(kMinCloudHeight, kMaxCloudHeight).VisibleIf(hasClouds);
        ENGINE_PROPERTY(t, "cloudThickness", GetCloudThickness, SetCloudThickness).Label("雲の厚さ", "Cloud thickness").Speed(kCloudDragSpeed).Range(0.0, kMaxCloudThickness).VisibleIf(hasClouds);
        ENGINE_PROPERTY(t, "cloudScale", GetCloudScale, SetCloudScale).Label("雲の大きさ（km）", "Cloud scale (km)").Speed(kCloudScaleDragSpeed).Range(kMinCloudScale, kMaxCloudScale).VisibleIf(hasClouds);
        ENGINE_PROPERTY(t, "windDirection", GetWindDirection, SetWindDirection).Label("風の向き（度）", "Wind direction").Speed(kAngleDragSpeed).Range(0.0, kMaxAzimuth).VisibleIf(hasClouds);
        ENGINE_PROPERTY(t, "windSpeed", GetWindSpeed, SetWindSpeed).Label("風の速さ（m/s）", "Wind speed (m/s)").Speed(kWindSpeedDragSpeed).Range(0.0, kMaxWindSpeed).VisibleIf(hasClouds);
        ENGINE_PROPERTY(t, "cloudShadowStrength", GetCloudShadowStrength, SetCloudShadowStrength).Label("雲の影の強さ", "Cloud shadow strength").Speed(kCloudDragSpeed).Range(0.0, 1.0).VisibleIf(hasClouds);
    }

    ENGINE_REGISTER_COMPONENT(SkyComponent, "Rendering");
} // namespace Engine
