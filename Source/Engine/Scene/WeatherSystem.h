#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class WetnessSystem;

    /// @brief 降る場所の降り物（WeatherArea::m_kind）。
    enum class WeatherAreaKind : std::uint8_t {
        Rain, ///< 雨（WeatherSystem の雨の強さを掛ける）
        Snow, ///< 雪（WeatherSystem の雪の強さを掛ける）
    };

    /// @brief 降る場所（WeatherSystem::AddArea。Game の雨雲の下など）。上から見た円（中心の xz と半径）の中だけに降る。縁の m_edgeWidth の幅で弱まる。
    struct WeatherArea final {
        /// @brief 降り始める高さの上限が無いことを表す値（m_ceilingHeight の既定）。
        static constexpr float kNoCeiling = std::numeric_limits<float>::max();

        Vector3 m_center;                               ///< 円の中心（ワールド。y は使わない）
        float m_radius = 10.0f;                         ///< 円の半径（m。0 より大きい）
        float m_edgeWidth = 2.0f;                       ///< 縁で弱まる幅（m。0 以上。半径より大きければ半径に収める）
        float m_intensity = 1.0f;                       ///< この場所の強さ（0〜1。全体の雨か雪の強さに掛ける）
        WeatherAreaKind m_kind = WeatherAreaKind::Rain; ///< 降り物
        /// 降り始める高さの上限（ワールドの y。雨雲の高さなど。有限の値。既定は上限なし）。雨と雪の粒を、これより下だけで生む。重なった場所は、高さごとに、
        /// それより上に上限がある場所のうち一番強い物で決める。粒を生む所だけで使い、濡れと GetIntensityAt は変えない。下げたときは、もう生まれた粒が残る（最大で数秒）
        float m_ceilingHeight = kNoCeiling;
    };

    /// @brief AddArea が返す鍵（RemoveArea と SetArea に渡す。0 は無効）。
    using WeatherAreaId = std::uint32_t;

    /// @brief Scene の天気の値（天気の見た目の w1。Scene が持ち、Scene::GetWeather で貸す。濡れの仕組みの WetnessSystem と同じ形で、FW12-ARC-005 の
    ///        「Engine の機能」に入らない）。
    /// @note  持つ物: 雨の強さ・雪の強さ（0〜1）、高さの霧（濃さ・基準の高さ・上への落ち方）、風（向きと強さ）、降る場所の列（最大 kMaxAreas）。
    ///        降る場所が 1 つも無いときは、どこにでも降る。1 つでもあれば、その円の中だけに降る（その降り物の場所が無い降り物は、どこにも降らない）。
    ///        Scene::LateUpdate の頭で Update が呼ばれ、雨の強さを濡れの仕組み（WetnessSystem::SetRainIntensity）へ渡す（天気の雨の強さか雨の場所を一度でも
    ///        書いた後だけ。書く前は、Game か Debug の窓が濡れの仕組みへ直に書いた雨の強さを、そのまま残す）。
    ///        Scene ごとの値で、Scene を下ろすと既定（晴れ、霧なし、風なし、場所なし）に戻る（Scene::Unload）。
    class WeatherSystem final {
    public:
        /// @brief 降る場所の数の上限。
        static constexpr std::size_t kMaxAreas = 16;

        /// @brief 霧の濃さの上限（1/m）。
        static constexpr float kMaxFogDensity = 1.0f;

        /// @brief 雨の強さ（0〜1。0 は降っていない、1 は大雨）を書く。外の値は 0〜1 に収める。有限でなければ、アサートで止め、受け付けない。
        void SetRainIntensity(float intensity);
        [[nodiscard]] float GetRainIntensity() const { return m_rainIntensity; }

        /// @brief 雪の強さ（0〜1）を書く。外の値は 0〜1 に収める。有限でなければ、アサートで止め、受け付けない。
        void SetSnowIntensity(float intensity);
        [[nodiscard]] float GetSnowIntensity() const { return m_snowIntensity; }

        /// @brief 高さの霧の濃さ（基準の高さでの、1 m あたりの消える割合。0 は霧なし。0〜kMaxFogDensity に収める）を書く。
        void SetFogDensity(float density);
        [[nodiscard]] float GetFogDensity() const { return m_fogDensity; }

        /// @brief 高さの霧の基準の高さ（ワールドの y。この高さで濃さが SetFogDensity の値になる）を書く。有限でなければ、アサートで止め、受け付けない。
        void SetFogBaseHeight(float height);
        [[nodiscard]] float GetFogBaseHeight() const { return m_fogBaseHeight; }

        /// @brief 高さの霧の上への落ち方（1/m。1 m 上がるごとに濃さが exp(-falloff) 倍。0.001〜10 に収める）を書く。
        void SetFogHeightFalloff(float falloff);
        [[nodiscard]] float GetFogHeightFalloff() const { return m_fogHeightFalloff; }

        /// @brief 霧の色の掛け値（見た目の色。各成分 0 以上の有限の値。既定は白。霧の色は、平行光源と環境光から作った色にこれを掛ける。天気の見た目の w3）。
        void SetFogTint(const Vector3& tint);
        [[nodiscard]] const Vector3& GetFogTint() const { return m_fogTint; }

        /// @brief 空の画素（何も描いていない所）に掛ける霧の距離（m。1 以上の有限の値。既定 1,000）。
        void SetFogMaxDistance(float distance);
        [[nodiscard]] float GetFogMaxDistance() const { return m_fogMaxDistance; }

        /// @brief 風（向きは xz の向き。長さは使わない。強さは m/秒。0 以上）を書く。向きの長さが 0 に近いときは、向きを変えない。
        void SetWind(const Vector3& direction, float strength);
        /// @brief 風の向き（xz の単位の向き。y は 0。既定は +x）。
        [[nodiscard]] const Vector3& GetWindDirection() const { return m_windDirection; }
        /// @brief 風の強さ（m/秒。既定は 0）。
        [[nodiscard]] float GetWindStrength() const { return m_windStrength; }

        /// @brief 降る場所を足す。
        /// @return 外すときの鍵（値が使えないか、kMaxAreas を超えるときは、アサートで止め、0）
        [[nodiscard]] WeatherAreaId AddArea(const WeatherArea& area);

        /// @brief 降る場所の値を書き替える（雨雲が動いたとき）。知らない鍵と使えない値は、アサートで止め、何もしない。
        void SetArea(WeatherAreaId id, const WeatherArea& area);

        /// @brief 降る場所を外す（知らない鍵と 0 は何もしない）。
        void RemoveArea(WeatherAreaId id);

        /// @brief 降る場所の数。
        [[nodiscard]] std::size_t GetAreaCount() const { return m_areas.size(); }

        /// @brief 降る場所の値（足した順。i < GetAreaCount）。
        [[nodiscard]] const WeatherArea& GetArea(std::size_t index) const { return m_areas[index].m_area; }

        /// @brief その降り物の場所が 1 つでもあるか。
        [[nodiscard]] bool HasAreas(WeatherAreaKind kind) const;

        /// @brief ワールドの点の、その降り物の強さ（0〜1）。場所が無ければ全体の値。あれば、全体の値 × その点を含む場所の強さと縁の弱まりの一番大きい値
        ///        （上から見た円だけで決め、高さの上限は見ない）。
        [[nodiscard]] float GetIntensityAt(WeatherAreaKind kind, const Vector3& worldPoint) const;

        /// @brief 天気の値を進めて、濡れの仕組みへ渡す（Scene::LateUpdate の頭が呼ぶ）。
        void Update(float deltaTime, WetnessSystem& wetness);

        /// @brief 雷を落とす（天気の見た目の w4）。地面の点に、明るさの曲線（kLightningDuration 秒）と稲妻の帯と点光源を出す（Scene::CollectRender が描く入力にする）。
        ///        雷の途中で呼ぶと、新しい雷で置き換える。有限でない点は、アサートで止め、受け付けない。
        void TriggerLightning(const Vector3& groundPoint);

        /// @brief 雷が光っている途中か。
        [[nodiscard]] bool IsLightningActive() const { return m_isLightningActive; }

        /// @brief 今の雷の明るさ（0〜1。曲線 × 強さ（0.5 + 0.5 × 雨の強さ）。雷が無ければ 0）。
        [[nodiscard]] float GetLightningFlash() const;

        /// @brief 稲妻の帯を出す間か（雷の最初の kLightningBoltSeconds 秒）。
        [[nodiscard]] bool IsLightningBoltVisible() const { return m_isLightningActive && m_lightningElapsed < kLightningBoltSeconds; }

        /// @brief 今の雷の地面の点と、折れ線の乱数の種。
        [[nodiscard]] const Vector3& GetLightningGroundPoint() const { return m_lightningGround; }
        [[nodiscard]] std::uint32_t GetLightningSeed() const { return m_lightningSeed; }

        /// @brief 雷の長さ（秒）と、稲妻の帯を出す長さ（秒）。
        static constexpr float kLightningDuration = 0.6f;
        static constexpr float kLightningBoltSeconds = 0.2f;

        /// @brief 稲妻の折れ線の点の数と、地面から雲までの高さ（m）と、横のずれの最大（m）。
        static constexpr std::size_t kLightningBoltPointCount = 12;
        static constexpr float kLightningBoltHeight = 150.0f;
        static constexpr float kLightningBoltMaxOffset = 8.0f;

        /// @brief 雷の明るさの曲線（0〜1。経過の秒で決まる。0〜0.08 で 1、0.15 で 0.15、0.2〜0.28 にもう一度 0.8、kLightningDuration で 0）。
        [[nodiscard]] static float ComputeLightningCurve(float elapsed);

        /// @brief 稲妻の折れ線（地面の点から kLightningBoltHeight 上まで。点 0 が雲、最後が地面。横のずれは種で決まり、真ん中ほど大きい）。
        static void BuildLightningBolt(const Vector3& groundPoint, std::uint32_t seed, std::array<Vector3, kLightningBoltPointCount>& outPoints);

        /// @brief 降る場所の値が使えるか（有限、半径 > 0、縁 >= 0、強さが 0〜1）。
        [[nodiscard]] static bool IsValidArea(const WeatherArea& area);

    private:
        /// @brief 降る場所と、その鍵。
        struct AreaEntry final {
            WeatherAreaId m_id = 0;
            WeatherArea m_area;
        };

        /// @brief その降り物の全体の強さ。
        [[nodiscard]] float GetGlobalIntensity(WeatherAreaKind kind) const { return kind == WeatherAreaKind::Rain ? m_rainIntensity : m_snowIntensity; }

        float m_rainIntensity = 0.0f;                ///< 雨の強さ（0〜1）
        float m_snowIntensity = 0.0f;                ///< 雪の強さ（0〜1）
        float m_fogDensity = 0.0f;                   ///< 高さの霧の濃さ（1/m。0 は霧なし）
        float m_fogBaseHeight = 0.0f;                ///< 高さの霧の基準の高さ（ワールドの y）
        float m_fogHeightFalloff = 0.2f;             ///< 高さの霧の上への落ち方（1/m）
        Vector3 m_fogTint{ 1.0f, 1.0f, 1.0f };       ///< 霧の色の掛け値（見た目の色）
        float m_fogMaxDistance = 1000.0f;            ///< 空の画素に掛ける霧の距離（m）
        Vector3 m_windDirection{ 1.0f, 0.0f, 0.0f }; ///< 風の向き（xz の単位の向き）
        float m_windStrength = 0.0f;                 ///< 風の強さ（m/秒）
        std::vector<AreaEntry> m_areas;              ///< 降る場所（足した順）
        WeatherAreaId m_lastAreaId = 0;              ///< 最後に渡した鍵
        Vector3 m_lightningGround;                   ///< 雷の地面の点
        float m_lightningElapsed = 0.0f;             ///< 雷の経過の秒
        std::uint32_t m_lightningSeed = 0;           ///< 雷の折れ線の乱数の種（落とすたびに増える）
        bool m_isLightningActive = false;            ///< 雷が光っている途中か
        bool m_isDrivingWetness = false;             ///< 天気の雨を書いたか（雨の強さか雨の場所。書くまでは濡れの仕組みの雨の強さに触れない）
    };
} // namespace Engine
