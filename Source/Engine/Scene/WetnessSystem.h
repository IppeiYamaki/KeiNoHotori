#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Render/GpuParticleHits.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class Wetness;
    class WetnessVolume;

    /// @brief 水面の高さを答える口（WetnessSystem::AddWaterSurface）。ワールドの点の真上か真下に水面があれば、その高さ（ワールドの y）を返し、無ければ std::nullopt。
    using WaterHeightQuery = std::function<std::optional<float>(const Vector3& worldPoint)>;

    /// @brief AddWaterSurface が返す鍵（RemoveWaterSurface に渡す。0 は無効）。
    using WaterSurfaceId = std::uint32_t;

    /// @brief しぶきを聞く口（WetnessSystem::AddSplashListener）。AddWetnessAt の中心（ワールド）・半径・量を受ける（地形の濡れの絵など、Wetness の無い物が使う）。
    using SplashListener = std::function<void(const Vector3& center, float radius, float amount)>;

    /// @brief AddSplashListener が返す鍵（RemoveSplashListener に渡す。0 は無効）。
    using SplashListenerId = std::uint32_t;

    /// @brief 雨の降る場所（WetnessSystem::SetRainAreas。天気の WeatherSystem が雨雲の下などを渡す）。上から見た円（中心の xz と半径）の中だけに降り、縁の幅で弱まる。
    struct RainArea final {
        Vector3 m_center;         ///< 円の中心（ワールド。y は使わない）
        float m_radius = 10.0f;   ///< 円の半径（m。0 より大きい）
        float m_edgeWidth = 0.0f; ///< 縁で弱まる幅（m。0 以上。半径より大きければ半径に収める）
        float m_intensity = 1.0f; ///< この場所の雨の強さ（0〜1。全体の雨の強さは掛けない。渡す側が掛けておく）
    };

    /// @brief 雨の降る場所の、上から見た円の中の割合（中心から半径 − 縁の幅までは 1、半径で 0 へ線形に落ちる。外は 0）。
    [[nodiscard]] float ComputeRainAreaCoverage(const RainArea& area, const Vector3& worldPoint);

    /// @brief Scene の全体の濡れの値と口を持つ部品（濡れの仕組みの wt0・wt1。Scene が持ち、Scene::GetWetness で貸す。Scene の層の口なので、FW12-ARC-005 の
    ///        「Engine の機能」に入らない）。
    /// @note  持つ物: 雨の強さ（天気か Game が SetRainIntensity で書く）、動いている Wetness と WetnessVolume の列（それぞれが OnStart と OnEnable で
    ///        登録し、OnDisable と OnDestroy で外す）、水面の高さを答える口（水の Component や Game の水の計算が AddWaterSurface で足す）。Wetness の Component が LateUpdate で、
    ///        雨・雨よけの箱・濡らす箱・水面をここに問い、自分の濡れを上げる。しぶき（AddWetnessAt）は、その場で、近くの Wetness に足す。
    ///        Scene ごとの値で、Scene を下ろすと既定（雨なし、口なし）に戻る（Scene::Unload）。
    class WetnessSystem final {
    public:
        /// @brief 雨の強さ（0〜1。0 は降っていない、1 は大雨）を書く。
        /// @param intensity 0〜1（外の値は 0〜1 に収める。有限でなければ、アサートで止め、受け付けない）
        void SetRainIntensity(float intensity);

        /// @brief 雨の強さ（0〜1。既定は 0）。雨の降る場所がある間は、全体には降らない（場所の外は 0。GetRainIntensityAt）。
        [[nodiscard]] float GetRainIntensity() const { return m_rainIntensity; }

        /// @brief 雨の降る場所の列を置き換える（空なら、どこにでも全体の雨の強さで降る形に戻る。天気の見た目の w1。追加の問 5-1 の A）。
        /// @note  使えない場所（有限でない、半径が 0 以下、縁が負、強さが 0〜1 の外）があるか、kMaxRainAreas を超えるときは、アサートで止め、列を変えない。
        void SetRainAreas(std::span<const RainArea> areas);

        /// @brief 雨の降る場所の列（置いた順）。
        [[nodiscard]] std::span<const RainArea> GetRainAreas() const { return m_rainAreas; }

        /// @brief 雨の降る場所が 1 つでもあるか。
        [[nodiscard]] bool HasRainAreas() const { return !m_rainAreas.empty(); }

        /// @brief ワールドの点の雨の強さ（0〜1）。場所が無ければ全体の雨の強さ。あれば、その点を含む場所の強さ × 縁の割合の一番大きい値（雨よけの箱は見ない）。
        [[nodiscard]] float GetRainIntensityAt(const Vector3& worldPoint) const;

        /// @brief 雨の降る場所の数の上限。
        static constexpr std::size_t kMaxRainAreas = 16;

        /// @brief しぶき: ワールドの点 center から半径 radius の中に原点がある、動いている Wetness の濡れに amount を足す（AddWetness。負なら乾かす）。
        /// @param radius 0 以上の有限の値（0 なら、原点がちょうど center の物だけ）
        /// @param amount 有限の値
        /// @return 足した Wetness の数（値が使えなければ、アサートで止め、0）
        /// @note  しぶきを聞く口（AddSplashListener）にも、同じ値を渡す（数には入れない）。
        std::size_t AddWetnessAt(const Vector3& center, float radius, float amount);

        /// @brief 滴（wt4）が当たった点を書く入れ物（流れが on の Wetness が、描く要求に持たせる。GpuParticlePass が読み戻して足す）。
        [[nodiscard]] const std::shared_ptr<GpuParticleHitFeedback>& GetDripHitFeedback() const { return m_dripHits; }

        /// @brief 入れ物にたまった滴の当たりを、1 つずつ AddWetnessAt（半径 kDripHitRadius、量は当たりの値）で濡らし、入れ物を空にする（流れが on の Wetness の
        ///        LateUpdate が呼ぶ。同じフレームの 2 つ目からは空なので何もしない）。
        /// @return 濡らした当たりの数
        std::size_t ApplyDripHits();

        /// @brief 滴が当たった所を濡らす半径（m）。
        static constexpr float kDripHitRadius = 0.15f;

        /// @brief しぶきを聞く口を足す（地形の濡れの絵が使う）。
        /// @return 外すときの鍵（listener が空なら、アサートで止め、0）
        [[nodiscard]] SplashListenerId AddSplashListener(SplashListener listener);

        /// @brief AddSplashListener の口を外す（知らない鍵と 0 は何もしない）。
        void RemoveSplashListener(SplashListenerId id);

        /// @brief 水面の高さを答える口を足す（池・川・海の Component や、Game の水の計算が使う）。
        /// @return 外すときの鍵（query が空なら、アサートで止め、0）
        [[nodiscard]] WaterSurfaceId AddWaterSurface(WaterHeightQuery query);

        /// @brief AddWaterSurface の口を外す（知らない鍵と 0 は何もしない）。
        void RemoveWaterSurface(WaterSurfaceId id);

        /// @brief 水面の高さを答える口が 1 つでもあるか（地形が、口の無い間は格子を問わずに済ませる）。
        [[nodiscard]] bool HasWaterSurfaces() const { return !m_waterSurfaces.empty(); }

        /// @brief ワールドの点 worldPoint の水面の高さ（答えた口のうちの一番高い値。どの口も答えなければ std::nullopt）。
        [[nodiscard]] std::optional<float> FindWaterHeight(const Vector3& worldPoint) const;

        /// @brief ワールドの点が、動いている RainShelter の箱のどれかの中か。
        [[nodiscard]] bool IsRainSheltered(const Vector3& worldPoint) const;

        /// @brief ワールドの点を中に含む、動いている Wet の箱の毎秒の濡れの和（どれにも入っていなければ 0）。
        [[nodiscard]] float SumVolumeWettingRate(const Vector3& worldPoint) const;

        /// @brief 動いている Wetness の数（Debug の窓とテスト用）。
        [[nodiscard]] std::size_t GetWetnessCount() const { return m_wetnesses.size(); }

        /// @brief 動いている Wetness の列（借用。登録の順。Debug の窓「濡れ」が、流れが on の物を数える）。
        [[nodiscard]] std::span<Wetness* const> GetWetnesses() const { return m_wetnesses; }

        /// @brief 動いている WetnessVolume の数（Debug の窓とテスト用）。
        [[nodiscard]] std::size_t GetVolumeCount() const { return m_volumes.size(); }

        /// @brief 水面の高さを答える口の数（Debug の窓とテスト用）。
        [[nodiscard]] std::size_t GetWaterSurfaceCount() const { return m_waterSurfaces.size(); }

        /// @brief Wetness が OnStart と OnEnable で登録し、OnDisable と OnDestroy で外す（同じ物を 2 回は入れない）。
        void RegisterWetness(Wetness* wetness);
        void UnregisterWetness(Wetness* wetness);

        /// @brief WetnessVolume が OnStart と OnEnable で登録し、OnDisable と OnDestroy で外す（同じ物を 2 回は入れない）。
        void RegisterVolume(const WetnessVolume* volume);
        void UnregisterVolume(const WetnessVolume* volume);

    private:
        /// @brief 水面の高さを答える口と、その鍵。
        struct WaterSurface final {
            WaterSurfaceId m_id = 0;
            WaterHeightQuery m_query;
        };

        /// @brief しぶきを聞く口と、その鍵。
        struct SplashEntry final {
            SplashListenerId m_id = 0;
            SplashListener m_listener;
        };

        float m_rainIntensity = 0.0f;                                                                    ///< 雨の強さ（0〜1）
        std::vector<Wetness*> m_wetnesses;                                                               ///< 動いている Wetness（借用）
        std::vector<const WetnessVolume*> m_volumes;                                                     ///< 動いている WetnessVolume（借用）
        std::vector<WaterSurface> m_waterSurfaces;                                                       ///< 水面の高さを答える口
        std::vector<SplashEntry> m_splashListeners;                                                      ///< しぶきを聞く口
        std::vector<RainArea> m_rainAreas;                                                               ///< 雨の降る場所（空ならどこにでも降る。w1）
        std::shared_ptr<GpuParticleHitFeedback> m_dripHits = std::make_shared<GpuParticleHitFeedback>(); ///< 滴の当たりの入れ物（パスと分け合う。wt4）
        SplashListenerId m_lastSplashListenerId = 0;                                                     ///< 最後に渡した鍵
        WaterSurfaceId m_lastWaterSurfaceId = 0;                                                         ///< 最後に渡した鍵
    };
} // namespace Engine
