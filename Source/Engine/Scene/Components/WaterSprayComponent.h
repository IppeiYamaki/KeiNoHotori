#pragma once

#include <span>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    struct WaterSpraySourceData;

    /// @brief 水しぶきの出どころ 1 つ（WaterSprayComponent::SetSources）。滝つぼ、瀬、岩に当たる流れなど。
    struct WaterSpraySource final {
        Vector3 m_position;                         ///< 出す所（ワールド。泡の輪は、この高さの水平な面に寝かせる。線と奥行きがあれば、その真ん中）
        Vector3 m_velocity = { 0.0f, 3.0f, 0.0f };  ///< しずくを飛ばす向きと速さ（m/秒。密なしぶきと霧はこれを弱めて使う）
        float m_spreadDegrees = 35.0f;              ///< 飛ばす向きの広がり（円錐の半分の角。度。0〜90）
        float m_dropletRate = 120.0f;               ///< しずく（伸ばした板）の毎秒の数
        float m_cloudRate = 30.0f;                  ///< 密なしぶき（柔らかい板を削って消す）の毎秒の数
        float m_foamRate = 4.0f;                    ///< 泡の輪の毎秒の数
        float m_mistRate = 3.0f;                    ///< 霧（大きく薄い板。逆光で明るい）の毎秒の数
        float m_intensity = 1.0f;                   ///< 強さ（0〜1。層の毎秒の数に掛ける。Game が流れの速さと段差から決める）
        Vector3 m_halfLine = { 0.0f, 0.0f, 0.0f };  ///< 線の半分（m。出す所を m_position ± m_halfLine の線の上から一様に選ぶ。0 なら線なし）
        Vector3 m_halfDepth = { 0.0f, 0.0f, 0.0f }; ///< 奥行きの半分（m。線から ± m_halfDepth の帯に広げる。向きは Game が決める。0 なら奥行きなし）
        float m_cloudSizeScale = 1.0f;              ///< 密なしぶきの板の大きさの倍率（既定 1。kMinWaterSprayCloudSizeScale〜kMaxWaterSprayCloudSizeScale に収め、1/64 刻みで粒に持たせる）
    };

    /// @brief 密なしぶきの大きさの倍率の下限と上限（粒の印の 8 ビットに 1/64 刻みで入れるため、上限は 255/64）。
    inline constexpr float kMinWaterSprayCloudSizeScale = 0.125f;
    inline constexpr float kMaxWaterSprayCloudSizeScale = 255.0f / 64.0f;

    /// @brief 落差から決める、水しぶきの 1 m あたりの数に掛ける値と、上へ飛ばす速さ（ComputeFallSprayScale。R の水しぶきの高さ）。
    struct FallSprayScale final {
        float m_height = 1.0f;  ///< 高さの倍率 H（落差 ÷ kFallSprayReferenceDrop を kFallSprayMinScale〜kFallSprayMaxScale に収めた値）
        float m_droplet = 1.0f; ///< しずくに掛ける値（H^0.5）
        float m_cloud = 1.0f;   ///< 密なしぶきに掛ける値（H^0.75）
        float m_foam = 1.0f;    ///< 泡の輪に掛ける値（H^0.25）
        float m_mist = 1.0f;    ///< 霧に掛ける値（H）
        float m_upSpeed = 3.0f; ///< 上へ飛ばす速さ（m/秒。水面に着く速さ √(2 g 落差) × kFallSprayUpSpeedRatio を kFallSprayMinUpSpeed〜kFallSprayMaxUpSpeed に収めた値）
    };

    /// @brief 基準の落差（m。この落差で、掛ける値が全部 1。ユーザーの答え「0.5 m（白く）」）。
    inline constexpr float kFallSprayReferenceDrop = 0.5f;
    /// @brief 高さの倍率 H の下限と上限（下限は低い段でも少し白くするため。上限は重さと粒の数の上限のため。4 は仮で、重さを測って決める）。
    inline constexpr float kFallSprayMinScale = 0.3f;
    inline constexpr float kFallSprayMaxScale = 4.0f;
    /// @brief 上へ飛ばす速さの、水面に着く速さに対する割合と、下限・上限（m/秒）。
    inline constexpr float kFallSprayUpSpeedRatio = 0.7f;
    inline constexpr float kFallSprayMinUpSpeed = 1.5f;
    inline constexpr float kFallSprayMaxUpSpeed = 6.0f;

    /// @brief 落差から、水しぶきの層ごとの 1 m あたりの数に掛ける値と、上へ飛ばす速さを決める（高い所から落ちた水ほど、細かい物ほど多く、高く上がる）。
    /// @param dropMeters 落差（m。落ち口か段の上の水面と、落ちた所の水面の差。負・有限でない値は 0 として扱う）
    /// @note  使う側が、自分の 1 m あたりの値 × 掛ける値 × 線の長さを WaterSpraySource の毎秒の数に、m_upSpeed を飛ばす速さの上の分に入れて渡す。
    ///        水の量（幅 1 m あたり）は、今までどおり m_intensity（0〜1）で渡す（落差の分は、0〜1 の強さに入れない）。
    ///        m_upSpeed は全部の層で 1 つ。WaterSpraySource::m_velocity の上の成分を、この値に置き換えて渡す（層ごとの速さは、今までどおり
    ///        シェーダーがこの速さを弱めて使う）。前の値を持たず、渡した落差だけで決まる（使う側が、落差の変化をなめらかにする）。
    [[nodiscard]] FallSprayScale ComputeFallSprayScale(float dropMeters);

    /// @brief 水しぶき（R の水しぶき。Game01 の滝と瀬）。Game が出どころの列を渡すと、GPU の粒の土台に、4 つの層（しずく・密なしぶき・泡の輪・霧）を生む
    ///        （生むのは WeatherParticlePass。描き方は GpuParticlePass。密なしぶき・泡の輪・霧は、場面の深度で縁を柔らかく消し、霧は逆光で明るく抜ける）。
    /// @note  出どころの列は保存しない（Game が渡す値）。欄（全体の量、出す距離）は保存する。カメラから「出す距離」より遠い出どころは生まない。
    ///        Scene::CollectRender が、動いている間だけ、描く入力（RenderFrame::m_weatherParticles）に足す。全部の水しぶきで、出どころは 64 個まで（近い順）。
    ///        距離と近い順は、線への最短の距離で比べる（奥行きの分は数えない）。線か奥行きのある出どころは、境目（出す距離か、選ばれなかった中で一番近い
    ///        出どころの距離の近い方）の手前で、毎秒の数をなめらかに 0 まで減らす（WeatherParticlePass。点は今までどおり、境目で急に出入りする）。
    ///        毎秒の数は、出どころ全体の数（線の長さで割らない。Game が 1 m あたりの数 × 線の長さで決める）。
    class WaterSprayComponent final : public Component {
    public:
        WaterSprayComponent();
        ~WaterSprayComponent() override;

        /// @brief 欄の表（全体の量、出す距離）。
        static void Describe(TypeBuilder<WaterSprayComponent>& t);

        /// @brief 出どころの列を置き換える（使えない出どころ（有限でない、数が負、強さが 0〜1 の外。線と奥行きは有限なら向きも長さも問わない）は捨てる）。
        void SetSources(std::span<const WaterSpraySource> sources);
        [[nodiscard]] std::span<const WaterSpraySource> GetSources() const { return m_sources; }

        /// @brief 全体の量（0〜1。全部の出どころの層の毎秒の数に掛ける。既定 1）。
        void SetAmount(float amount);
        [[nodiscard]] float GetAmount() const { return m_amount; }

        /// @brief 出す距離（m。カメラからこれより遠い出どころは生まない。0 より大きい有限の値。既定 80）。
        void SetMaxDistance(float distance);
        [[nodiscard]] float GetMaxDistance() const { return m_maxDistance; }

        /// @brief 描く入力に足す（Scene::CollectRender が呼ぶ。カメラの位置で、線への最短の距離が出す距離より遠い出どころを外す）。
        void AppendRenderData(const Vector3& cameraPosition, std::vector<WaterSpraySourceData>& outSources) const;

        /// @brief 出どころ 1 つを描く入力にする（強さと全体の量を層の毎秒の数に掛け、広がりの角を cos にし、線と奥行きと出す距離を写す）。テスト用に公開する。
        [[nodiscard]] static WaterSpraySourceData BuildSourceData(const WaterSpraySource& source, float amount, float maxDistance = 0.0f);

    private:
        std::vector<WaterSpraySource> m_sources; ///< 出どころ
        float m_amount = 1.0f;                   ///< 全体の量（0〜1）
        float m_maxDistance = 80.0f;             ///< 出す距離（m）
    };
} // namespace Engine
