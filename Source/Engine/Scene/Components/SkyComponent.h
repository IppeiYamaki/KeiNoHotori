#pragma once

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    struct SkySettings;

    /// @brief 空の値（空は前もって作った大気の表を読む式で描く。9e2w の a③・a⑥）。カメラ（CameraComponent）と同じ GameObject に付けると、そのカメラの背景が、光の向きにそろった太陽のある空になる
    ///        （Scene がカメラを選んだときに読み、SkyPass が不透明の物の後に描く）。付けていないカメラと、止めた SkyComponent のカメラは、
    ///        背景の色（CameraComponent::SetClearColor）の 1 色。
    /// @note  太陽の向きは、既定では持たない（向きは、Scene が平行光源に選ぶ LightComponent（動いている LightType::Directional のうち最初の 1 つ）の
    ///        向きの逆、色はその光の色 × 強さ。LightComponent の無い場面は既定の光。点光源とスポットだけの場面は光の色が 0 なので、
    ///        太陽の円は消え、空の散乱は残る）。SetSunDirectionOverrideEnabled で太陽の向きを自分で決められる（夜に平行光源を月にするとき。9e2w の a④）。
    ///        範囲の外と有限でない値はアサートし、置かない。
    class SkyComponent final : public Component {
    public:
        /// @brief 値の既定と範囲（インスペクターの欄も、この範囲に収める）。
        static constexpr float kDefaultSunSize = 0.04f;
        static constexpr float kMaxSunSize = 1.0f;
        static constexpr float kDefaultSunSizeConvergence = 5.0f;
        static constexpr float kMinSunSizeConvergence = 1.0f;
        static constexpr float kMaxSunSizeConvergence = 10.0f;
        static constexpr float kDefaultAtmosphereThickness = 1.0f;
        static constexpr float kMaxAtmosphereThickness = 5.0f;
        static constexpr Vector3 kDefaultSkyTint = { 0.5f, 0.5f, 0.5f };
        static constexpr Vector3 kDefaultGroundColor = { 0.369f, 0.349f, 0.341f };
        static constexpr float kDefaultExposure = 1.3f;
        static constexpr float kMaxExposure = 8.0f;
        static constexpr float kDefaultEnvironmentIntensity = 1.0f;
        static constexpr float kMaxEnvironmentIntensity = 8.0f;
        static constexpr float kDefaultAtmosphereScale = 1.0f;
        static constexpr float kMaxAtmosphereScale = 5.0f;
        static constexpr float kDefaultPlanetRadius = 6360.0f;
        static constexpr float kMinPlanetRadius = 1000.0f;
        static constexpr float kMaxPlanetRadius = 20000.0f;
        static constexpr float kDefaultSunElevation = 45.0f;
        static constexpr float kDefaultMoonElevation = 45.0f;
        static constexpr float kDefaultMoonAzimuth = 180.0f;
        static constexpr float kMaxElevation = 90.0f;
        static constexpr float kMaxAzimuth = 360.0f;
        static constexpr float kDefaultCelestialIntensity = 1.0f;
        static constexpr float kMaxCelestialIntensity = 8.0f;
        static constexpr float kDefaultHazeDistanceScale = 1.0f;
        static constexpr float kMaxHazeDistanceScale = 100.0f;
        static constexpr float kMaxCloudCoverage = 1.0f;
        static constexpr float kDefaultCloudLayerDepth = 1.6f;
        static constexpr float kMinCloudLayerDepth = 0.1f;
        static constexpr float kMaxCloudLayerDepth = 12.0f;
        static constexpr float kDefaultCloudHeight = 1500.0f;
        static constexpr float kMinCloudHeight = 100.0f;
        static constexpr float kMaxCloudHeight = 10000.0f;
        static constexpr float kDefaultCloudThickness = 1.0f;
        static constexpr float kMaxCloudThickness = 4.0f;
        static constexpr float kDefaultCloudScale = 8.0f;
        static constexpr float kMinCloudScale = 0.5f;
        static constexpr float kMaxCloudScale = 50.0f;
        static constexpr float kDefaultWindDirection = 45.0f;
        static constexpr float kDefaultWindSpeed = 10.0f;
        static constexpr float kMaxWindSpeed = 100.0f;
        static constexpr float kDefaultCloudShadowStrength = 0.7f;

        SkyComponent();
        ~SkyComponent() override;

        /// @brief 欄の表（太陽、大気、色味、地面の色、露出、環境の光。インスペクター、コードとしてコピー、保存に使う。エンジン化の E1）。
        static void Describe(TypeBuilder<SkyComponent>& t);

        /// @brief 太陽の大きさ（0〜kMaxSunSize の有限の値。既定 kDefaultSunSize）。大きいほど太陽の円と周りの光が広がる（0 で円はほぼ見えない）。
        void SetSunSize(float sunSize);
        [[nodiscard]] float GetSunSize() const { return m_sunSize; }

        /// @brief 太陽の集まり（kMinSunSizeConvergence〜kMaxSunSizeConvergence の有限の値。既定 kDefaultSunSizeConvergence）。大きいほど太陽の円が小さい。
        void SetSunSizeConvergence(float convergence);
        [[nodiscard]] float GetSunSizeConvergence() const { return m_sunSizeConvergence; }

        /// @brief 大気の厚さ（0〜kMaxAtmosphereThickness の有限の値。既定 kDefaultAtmosphereThickness）。大きいほど空の散乱が強く、夕方の赤みが強い。
        void SetAtmosphereThickness(float thickness);
        [[nodiscard]] float GetAtmosphereThickness() const { return m_atmosphereThickness; }

        /// @brief 色味（各成分 0〜1 の有限の値。既定 kDefaultSkyTint の灰色で、既定の波長）。散乱の波長をずらして、空の色を変える。
        ///        1 を大きく超えると波長が 0 以下になるので、0〜1 に限る。
        void SetSkyTint(const Vector3& tint);
        [[nodiscard]] const Vector3& GetSkyTint() const { return m_skyTint; }

        /// @brief 地面の色（ガンマの値。各成分が有限で 0 以上。既定 kDefaultGroundColor）。大気の表では地面の反射率として、地平線より下の色と空の明るさに効く。
        void SetGroundColor(const Vector3& groundColor);
        [[nodiscard]] const Vector3& GetGroundColor() const { return m_groundColor; }

        /// @brief 露出（0〜kMaxExposure の有限の値。既定 kDefaultExposure）。空と地面の色に掛ける（太陽の円には掛けない）。
        void SetExposure(float exposure);
        [[nodiscard]] float GetExposure() const { return m_exposure; }

        /// @brief 空から作る環境の光（9e1c。既定 false）。on なら、この空から作った鏡面のキューブマップと拡散の球面調和で、Pbr の拡散と鏡面と
        ///        Lit の拡散を照らす（LightComponent の環境光の色の代わり。Toon は使わない）。環境の光に効く値（大気の厚さ、色味、地面の色、散乱の倍率、惑星の半径、露出と、太陽の向き、月の散乱）が
        ///        変わったフレームだけ、RenderSystem が作り直す。太陽の円、星、月の円盤は入れない（太陽は平行光源の光として当たる）ので、太陽の大きさと集まり、光の色と強さ、
        ///        星の値は、変えても作り直さない。
        void SetEnvironmentLightingEnabled(bool isEnabled) { m_isEnvironmentLightingEnabled = isEnabled; }
        [[nodiscard]] bool IsEnvironmentLightingEnabled() const { return m_isEnvironmentLightingEnabled; }

        /// @brief 環境の光の強さ（0〜kMaxEnvironmentIntensity の有限の値。既定 kDefaultEnvironmentIntensity）。環境の光に掛ける。0 なら環境の光を使わず、
        ///        環境光の色に戻る。9e1c。
        void SetEnvironmentIntensity(float intensity);
        [[nodiscard]] float GetEnvironmentIntensity() const { return m_environmentIntensity; }

        /// @brief 新しい空の Rayleigh の散乱の倍率（0〜kMaxAtmosphereScale の有限の値。既定 1）。大きいほど空が青く、夕方が赤い。
        void SetAtmosphereRayleighScale(float scale);
        [[nodiscard]] float GetAtmosphereRayleighScale() const { return m_atmosphereRayleighScale; }

        /// @brief 新しい空の Mie の散乱と吸収の倍率（0〜kMaxAtmosphereScale の有限の値。既定 1）。大きいほど地平線と太陽の周りが白く霞む。
        void SetAtmosphereMieScale(float scale);
        [[nodiscard]] float GetAtmosphereMieScale() const { return m_atmosphereMieScale; }

        /// @brief 新しい空のオゾンの吸収の倍率（0〜kMaxAtmosphereScale の有限の値。既定 1）。大きいほど夕暮れの天頂が青く残る。
        void SetAtmosphereOzoneScale(float scale);
        [[nodiscard]] float GetAtmosphereOzoneScale() const { return m_atmosphereOzoneScale; }

        /// @brief 新しい空の惑星の半径（km。kMinPlanetRadius〜kMaxPlanetRadius の有限の値。既定 6360）。大気の上端は半径 + 100 km。変えると全部の表を作り直す。
        void SetPlanetRadius(float radius);
        [[nodiscard]] float GetPlanetRadius() const { return m_planetRadius; }

        /// @brief 太陽の向きを自分で決めるか（9e2w の a④。既定 false で、太陽は平行光源の逆向き）。夜に平行光源を月にするときは true にして、太陽を地平線の下に置く。
        void SetSunDirectionOverrideEnabled(bool isEnabled) { m_hasSunDirection = isEnabled; }
        [[nodiscard]] bool IsSunDirectionOverrideEnabled() const { return m_hasSunDirection; }
        /// @brief 太陽の高さの角（度。-90〜90）と方位の角（度。0〜360。0 が +Z、90 が +X）。
        void SetSunElevation(float degrees);
        [[nodiscard]] float GetSunElevation() const { return m_sunElevation; }
        void SetSunAzimuth(float degrees);
        [[nodiscard]] float GetSunAzimuth() const { return m_sunAzimuth; }

        /// @brief 月を出すか（a④。既定 false）。on の間だけ、月の散乱の表を 1 枚作る。
        void SetMoonEnabled(bool isEnabled) { m_isMoonEnabled = isEnabled; }
        [[nodiscard]] bool IsMoonEnabled() const { return m_isMoonEnabled; }
        /// @brief 月の高さの角（度。-90〜90）と方位の角（度。0〜360）。
        void SetMoonElevation(float degrees);
        [[nodiscard]] float GetMoonElevation() const { return m_moonElevation; }
        void SetMoonAzimuth(float degrees);
        [[nodiscard]] float GetMoonAzimuth() const { return m_moonAzimuth; }
        /// @brief 月の明るさの倍率（0〜kMaxCelestialIntensity。既定 1）。円盤と光の輪と月の散乱に掛ける。
        void SetMoonIntensity(float intensity);
        [[nodiscard]] float GetMoonIntensity() const { return m_moonIntensity; }

        /// @brief 星の明るさの倍率（0〜kMaxCelestialIntensity。既定 1）。昼は空の明るさで消える。
        void SetStarIntensity(float intensity);
        [[nodiscard]] float GetStarIntensity() const { return m_starIntensity; }
        /// @brief 星の回りの角（度。0〜360）。天の北極のまわりに星を回す。
        void SetStarRotation(float degrees);
        [[nodiscard]] float GetStarRotation() const { return m_starRotation; }

        /// @brief 霞の距離の倍率（9e2w の a⑤。0〜kMaxHazeDistanceScale の有限の値。既定 1 = 現実どおり）。霞の表を引く距離に掛け、近い物も遠くのように霞ませる
        ///        （色は大気の式のまま）。0 なら霞を掛けない。
        void SetHazeDistanceScale(float scale);
        [[nodiscard]] float GetHazeDistanceScale() const { return m_hazeDistanceScale; }

        /// @brief 雲の量（9e2w の b。0〜kMaxCloudCoverage の有限の値。既定 0 で雲なし）。大きいほど空が雲で覆われ、星と月と太陽が隠れる。0 の間は雲の絵も作らない。
        void SetCloudCoverage(float coverage);
        /// @brief 空を体積の雲で描くか（9e2w の d。既定 false）。雲の量が 0 なら描かない。内蔵の GPU では、true でも 2D の層で描く。
        ///        影・水の反射・環境の光は、true でも 2D の層のまま。
        void SetVolumetricCloudsEnabled(bool enabled) { m_areVolumetricCloudsEnabled = enabled; }
        [[nodiscard]] bool AreVolumetricCloudsEnabled() const { return m_areVolumetricCloudsEnabled; }
        /// @brief 体積の雲に積乱雲を足すか（既定 false）。厚みは変えないので、SetCloudLayerDepth と一緒に使う（既定の厚みでは平たい）。
        void SetStormCloudEnabled(bool enabled) { m_isStormCloudEnabled = enabled; }
        [[nodiscard]] bool IsStormCloudEnabled() const { return m_isStormCloudEnabled; }
        /// @brief 体積の雲の、雲底から雲頂までの厚み（km。kMinCloudLayerDepth〜kMaxCloudLayerDepth の有限の値。既定 kDefaultCloudLayerDepth）。
        void SetCloudLayerDepth(float depthKm);
        [[nodiscard]] float GetCloudLayerDepth() const { return m_cloudLayerDepth; }
        [[nodiscard]] float GetCloudCoverage() const { return m_cloudCoverage; }
        /// @brief 雲の層の高さ（m。kMinCloudHeight〜kMaxCloudHeight の有限の値。既定 1500）。大気の高さで、ワールドの y = 0 は高さ 200 m（大気の表と同じ）。
        void SetCloudHeight(float height);
        [[nodiscard]] float GetCloudHeight() const { return m_cloudHeight; }
        /// @brief 雲の厚さ（0〜kMaxCloudThickness の有限の値。既定 1）。大きいほど雲が濃く、陰が暗い。
        void SetCloudThickness(float thickness);
        [[nodiscard]] float GetCloudThickness() const { return m_cloudThickness; }
        /// @brief 雲の模様の 1 枚の幅（km。kMinCloudScale〜kMaxCloudScale の有限の値。既定 8）。大きいほど雲が大きい。
        void SetCloudScale(float scale);
        [[nodiscard]] float GetCloudScale() const { return m_cloudScale; }
        /// @brief 風の向き（度。0〜360。0 が +Z、90 が +X へ流れる。既定 45）と速さ（m/s。0〜kMaxWindSpeed。既定 10）。雲を流す（R の天気の口が入るまでの仮の欄）。
        void SetWindDirection(float degrees);
        [[nodiscard]] float GetWindDirection() const { return m_windDirection; }
        void SetWindSpeed(float speed);
        [[nodiscard]] float GetWindSpeed() const { return m_windSpeed; }
        /// @brief 雲の影の強さ（0〜1 の有限の値。既定 0.7）。平行光源の影に、雲の濃さ × この値を掛ける。0 なら雲の影は無い。
        void SetCloudShadowStrength(float strength);
        [[nodiscard]] float GetCloudShadowStrength() const { return m_cloudShadowStrength; }

        /// @brief 風で雲を流す（雲の量と風の速さが 0 より大きいときだけ。ずれは模様の幅で巻き戻す）。
        void Update(float deltaTime) override;

        /// @brief 描画の値を作る（m_isEnabled は true）。
        [[nodiscard]] SkySettings BuildSkySettings() const;

    private:


        float m_sunSize = kDefaultSunSize;
        float m_sunSizeConvergence = kDefaultSunSizeConvergence;
        float m_atmosphereThickness = kDefaultAtmosphereThickness;
        Vector3 m_skyTint = kDefaultSkyTint;
        Vector3 m_groundColor = kDefaultGroundColor;
        float m_exposure = kDefaultExposure;
        bool m_isEnvironmentLightingEnabled = false;
        float m_environmentIntensity = kDefaultEnvironmentIntensity;
        float m_atmosphereRayleighScale = kDefaultAtmosphereScale;
        float m_atmosphereMieScale = kDefaultAtmosphereScale;
        float m_atmosphereOzoneScale = kDefaultAtmosphereScale;
        float m_planetRadius = kDefaultPlanetRadius;
        bool m_hasSunDirection = false;
        float m_sunElevation = kDefaultSunElevation;
        float m_sunAzimuth = 0.0f;
        bool m_isMoonEnabled = false;
        float m_moonElevation = kDefaultMoonElevation;
        float m_moonAzimuth = kDefaultMoonAzimuth;
        float m_moonIntensity = kDefaultCelestialIntensity;
        float m_starIntensity = kDefaultCelestialIntensity;
        float m_starRotation = 0.0f;
        float m_hazeDistanceScale = kDefaultHazeDistanceScale;
        bool m_areVolumetricCloudsEnabled = false;
        bool m_isStormCloudEnabled = false;
        float m_cloudLayerDepth = kDefaultCloudLayerDepth;
        float m_cloudCoverage = 0.0f;
        float m_cloudHeight = kDefaultCloudHeight;
        float m_cloudThickness = kDefaultCloudThickness;
        float m_cloudScale = kDefaultCloudScale;
        float m_windDirection = kDefaultWindDirection;
        float m_windSpeed = kDefaultWindSpeed;
        float m_cloudShadowStrength = kDefaultCloudShadowStrength;
        float m_cloudOffsetX = 0.0f; ///< 風で流れたずれ（km。保存しない）
        float m_cloudOffsetZ = 0.0f;
        double m_volumetricCloudOffsetX = 0.0; ///< 体積の雲の、風で流れたずれ（km。模様の幅 × kVolumetricCloudPeriod で巻き戻す。保存しない）
        double m_volumetricCloudOffsetZ = 0.0;
    };
} // namespace Engine
