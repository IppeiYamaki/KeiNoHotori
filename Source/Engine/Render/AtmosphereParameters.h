#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Utility/Math/ColorSpace.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 散乱の波長の既定（RGB）と、色味でずらす幅（色味 0 で既定 + 幅、0.5 で既定、1 で既定 − 幅）。大気の表の Rayleigh の散乱が使う（9e2w の a⑥ までは古い空の式も同じ値を使っていた）。
    inline constexpr Vector3 kSkyDefaultScatteringWavelength(0.65f, 0.57f, 0.475f);
    inline constexpr float kSkyScatteringWavelengthRange = 0.15f;

    /// @brief 地表の大気の係数の基準（1/km。地球の大気の、広く使われている測定に基づく値）。
    inline constexpr Vector3 kAtmosphereRayleighScattering(5.802e-3f, 13.558e-3f, 33.100e-3f);
    inline constexpr float kAtmosphereMieScattering = 3.996e-3f;
    inline constexpr float kAtmosphereMieAbsorption = 0.444e-3f;
    inline constexpr Vector3 kAtmosphereOzoneAbsorption(0.650e-3f, 1.881e-3f, 0.085e-3f);

    /// @brief 大気の表（AtmosphereTables）を決める値（9e2w の a③）。SkySettings から作る。露出と太陽の向きは入らない。
    struct AtmosphereParameters {
        Vector3 m_rayleighScattering; ///< 地表の Rayleigh の散乱（1/km）
        float m_mieScattering = 0.0f; ///< 地表の Mie の散乱（1/km）
        float m_mieAbsorption = 0.0f; ///< 地表の Mie の吸収（1/km）
        Vector3 m_ozoneAbsorption;    ///< オゾンの層の中心の吸収（1/km）
        Vector3 m_groundAlbedo;       ///< 地面の反射率（線形。0〜1）
        float m_groundRadius = 0.0f;  ///< 惑星（地面）の半径（km）
    };
    static_assert(sizeof(AtmosphereParameters) == 48,"欄を足したら IsSameAtmosphereParameters の比べ方（詰め物の無いビットの比べ）を見直す");

    /// @brief 空の設定から大気の値を作る。今の欄の意味を新しい値へ写す: 大気の厚さは密度の倍率、色味は Rayleigh の波長のずれ（0.5 で基準のまま）、
    ///        地面の色は反射率。Rayleigh・Mie・オゾンの倍率を掛ける。
    [[nodiscard]] inline AtmosphereParameters MakeAtmosphereParameters(const SkySettings& sky) {
        const auto tintScale = [](float defaultWavelength, float tint) {
            const float wavelength = defaultWavelength - kSkyScatteringWavelengthRange + (1.0f - tint) * (2.0f * kSkyScatteringWavelengthRange);
            const float ratio = defaultWavelength / wavelength;
            return ratio * ratio * ratio * ratio;
        };
        const float thickness = sky.m_atmosphereThickness;
        AtmosphereParameters parameters;
        parameters.m_rayleighScattering = Vector3(
            kAtmosphereRayleighScattering.x * tintScale(kSkyDefaultScatteringWavelength.x, sky.m_skyTint.x),
            kAtmosphereRayleighScattering.y * tintScale(kSkyDefaultScatteringWavelength.y, sky.m_skyTint.y),
            kAtmosphereRayleighScattering.z * tintScale(kSkyDefaultScatteringWavelength.z, sky.m_skyTint.z)
        ) * (thickness * sky.m_atmosphereRayleighScale);
        parameters.m_mieScattering = kAtmosphereMieScattering * thickness * sky.m_atmosphereMieScale;
        parameters.m_mieAbsorption = kAtmosphereMieAbsorption * thickness * sky.m_atmosphereMieScale;
        parameters.m_ozoneAbsorption = kAtmosphereOzoneAbsorption * (thickness * sky.m_atmosphereOzoneScale);
        const Vector3 ground = ToShaderColor(sky.m_groundColor);
        parameters.m_groundAlbedo = Vector3(std::clamp(ground.x, 0.0f, 1.0f), std::clamp(ground.y, 0.0f, 1.0f), std::clamp(ground.z, 0.0f, 1.0f));
        parameters.m_groundRadius = sky.m_planetRadius;
        return parameters;
    }

    /// @brief 大気の厚さ（km。上端の半径 = 惑星の半径 + この値。Atmosphere.hlsli の ATMOSPHERE_THICKNESS と同じ値）。
    inline constexpr float kAtmosphereThicknessKm = 100.0f;
    /// @brief カメラの y = 0 のときの視点の高さ（km）と、視点の高さの範囲（地面の少し上から、大気の上端の少し下まで）。
    inline constexpr float kAtmosphereBaseViewAltitudeKm = 0.2f;
    inline constexpr float kAtmosphereMinViewAltitudeKm = 0.01f;
    inline constexpr float kAtmosphereMaxViewAltitudeKm = kAtmosphereThicknessKm - 0.1f;
    /// @brief ワールドの 1 単位（1 m）を km にする倍率。
    inline constexpr float kAtmosphereWorldUnitToKm = 0.001f;

    /// @brief カメラのワールドの高さから、大気の表の視点の半径（km）を作る（y = 0 で 惑星の半径 + 0.2 km。範囲に収める。有限でない高さは y = 0 として扱う）。
    [[nodiscard]] inline float MakeAtmosphereViewRadius(float groundRadius, float cameraHeight) {
        const float height = std::isfinite(cameraHeight) ? cameraHeight : 0.0f;
        const float altitude = kAtmosphereBaseViewAltitudeKm + height * kAtmosphereWorldUnitToKm;
        return groundRadius + std::clamp(altitude, kAtmosphereMinViewAltitudeKm, kAtmosphereMaxViewAltitudeKm);
    }

    /// @brief 空の見え方と月の表を作り直す視点の高さの幅（km）と、視点の高さに掛ける割合。前に作ったときの視点の高さから、2 つの大きい方以上動いたときだけ作り直す
    ///        （9e2w の追加の問 6。値は Iris Xe の時間と、作り直す前後の絵の差で決めた）。
    inline constexpr float kAtmosphereRebuildHeightStepKm = 0.01f;
    inline constexpr float kAtmosphereRebuildHeightStepRatio = 0.01f;

    /// @brief 視点の半径が、前に作ったときの視点の半径から作り直す幅以上動いたか（前に作ったときの高さに割合を掛ける。有限でない値は作り直す側）。
    [[nodiscard]] inline bool ShouldRebuildAtmosphereViewRadius(float groundRadius, float builtViewRadius, float viewRadius) {
        const float step = std::max(kAtmosphereRebuildHeightStepKm, (builtViewRadius - groundRadius) * kAtmosphereRebuildHeightStepRatio);
        return !(std::abs(viewRadius - builtViewRadius) < step);
    }

    /// @brief 2 つの大気の値がビットで同じか（同じなら透過と多重散乱の表を作り直さない）。
    [[nodiscard]] inline bool IsSameAtmosphereParameters(const AtmosphereParameters& a, const AtmosphereParameters& b) {
        return std::memcmp(&a, &b, sizeof(AtmosphereParameters)) == 0;
    }

    /// @brief 月の明るさ 1 のときの、月の散乱の倍率（太陽の表と同じ式の明るさに掛ける。見た目で決めた値で、実際の比ではない）。
    inline constexpr float kSkyMoonScatterScale = 0.02f;
    /// @brief 月の明るさ 1 のときの、円盤の明るさ。
    inline constexpr float kSkyMoonDiskIntensity = 1.6f;
    /// @brief 暗い所の下限の青み（線形。空のパスだけが足す）。
    inline constexpr Vector3 kSkyNightFloor(0.0016f, 0.0026f, 0.0060f);

    /// @brief 高さの角と方位の角（度）から、長さ 1 の向きを作る（方位 0 が +Z、90 が +X）。
    [[nodiscard]] inline Vector3 MakeSkyDirection(float elevationDegrees, float azimuthDegrees) {
        constexpr float kToRadians = 3.14159265358979f / 180.0f;
        const float elevation = elevationDegrees * kToRadians;
        const float azimuth = azimuthDegrees * kToRadians;
        return Vector3(std::cos(elevation) * std::sin(azimuth), std::sin(elevation), std::cos(elevation) * std::cos(azimuth));
    }

    /// @brief 空の太陽へ向かう向き（口で渡された向きか、既定の「平行光源の逆向き」）。
    [[nodiscard]] inline Vector3 ResolveSkySunDirection(const SkySettings& sky, const LightData& light) {
        return sky.m_hasSunDirection ? sky.m_sunDirection : -light.m_direction.Normalized();
    }

    /// @brief 月の散乱の表が要る設定か。
    [[nodiscard]] inline bool IsSkyMoonRequested(const SkySettings& sky) { return sky.m_isMoonEnabled && sky.m_moonIntensity > 0.0f; }
} // namespace Engine
