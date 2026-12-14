#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    struct FireEmberSource;
    struct PunctualLightData;

    /// @brief 燃える点のまとまり 1 つ（FireLightComponent::BuildFireClusters の結果）。
    struct FireCluster final {
        Vector3 m_center;               ///< まとまりの点の重心（ワールド）
        std::uint32_t m_pointCount = 0; ///< まとまりの点の数
    };

    /// @brief 燃える火の光（天気の見た目の w5。地形の上の野火のような広い火）。Game が燃える点の列（ワールド）を渡すと、点を格子でまとめ、まとまりごとに
    ///        ちらつく点光源を 1 つ置き（光のクラスターの 1 つ）、火の粉（GPU の粒の Ember）を上へ舞わせる。
    /// @note  写真の体積の火（FireVolume。熱の値から光を出す）とは別の形。燃える点の列は保存しない（Game が渡す値）。欄（強さ、範囲、色、火の粉の多さ、ちらつき）は保存する。
    ///        Scene::CollectRender が、動いている間だけ、描く入力（点光源と火の粉の出どころ）に足す。
    class FireLightComponent final : public Component {
    public:
        FireLightComponent();
        ~FireLightComponent() override;

        /// @brief 欄の表（強さ、範囲、色、火の粉の多さ、ちらつき）。
        static void Describe(TypeBuilder<FireLightComponent>& t);

        /// @brief まとめる格子の大きさ（m）。
        static constexpr float kClusterCellSize = 2.0f;
        /// @brief 点光源の数の上限（点の多いまとまりから）。
        static constexpr std::size_t kMaxLights = 64;
        /// @brief 火の粉を出すまとまりの数の上限（点の多いまとまりから。WeatherParticlePass の kMaxEmberSources と同じ）。
        static constexpr std::size_t kMaxEmberSources = 32;
        /// @brief 点光源を、まとまりの重心から上げる高さ（m）。
        static constexpr float kLightLift = 0.6f;
        /// @brief 火の粉の 1 秒あたりの候補の数（点 1 つあたり）と、まとまり 1 つの上限。
        static constexpr float kEmbersPerPoint = 6.0f;
        static constexpr float kMaxEmbersPerCluster = 60.0f;

        /// @brief 燃える点の列（ワールド）を置き換える（空なら火は無い）。有限でない点は捨てる。
        void SetBurningPoints(std::span<const Vector3> points);
        [[nodiscard]] std::span<const Vector3> GetBurningPoints() const { return m_points; }

        /// @brief 今のまとまり（点の多い順。SetBurningPoints のたびに作り直す）。
        [[nodiscard]] std::span<const FireCluster> GetClusters() const { return m_clusters; }

        /// @brief 基準の強さ（0 以上の有限の値。点光源の強さは「基準の強さ × √点の数」。既定 2）。
        void SetIntensity(float intensity);
        [[nodiscard]] float GetIntensity() const { return m_intensity; }

        /// @brief 点光源の届く範囲（m。0 より大きい有限の値。既定 6）。
        void SetRange(float range);
        [[nodiscard]] float GetRange() const { return m_range; }

        /// @brief 光の色（見た目の色。各成分 0 以上の有限の値。既定 橙 (1, 0.55, 0.2)）。
        void SetColor(const Vector3& color);
        [[nodiscard]] const Vector3& GetColor() const { return m_color; }

        /// @brief 火の粉の多さ（0〜1。0 なら火の粉を出さない。既定 1）。
        void SetEmberAmount(float amount);
        [[nodiscard]] float GetEmberAmount() const { return m_emberAmount; }

        /// @brief ちらつきの強さ（0〜1。光の強さが 1 − 強さ 〜 1 倍で揺れる。既定 0.25）。
        void SetFlicker(float flicker);
        [[nodiscard]] float GetFlicker() const { return m_flicker; }

        /// @brief 描く入力に足す（Scene::CollectRender が呼ぶ）。time は揺れに使う秒。
        void AppendRenderData(double time, std::vector<PunctualLightData>& outLights, std::vector<FireEmberSource>& outEmbers) const;

        /// @brief 点を格子でまとめる（格子ごとの重心と点の数。点の多い順、同じ数なら格子の番号の順）。テスト用に公開する。
        static void BuildFireClusters(std::span<const Vector3> points, float cellSize, std::vector<FireCluster>& outClusters);

        /// @brief ちらつきの倍率（1 − flicker 〜 1）。テスト用に公開する。
        [[nodiscard]] static float ComputeFlicker(double time, std::uint32_t index, float flicker);

    private:
        std::vector<Vector3> m_points;                ///< 燃える点（ワールド）
        std::vector<FireCluster> m_clusters;          ///< まとまり（点の多い順）
        float m_intensity = 2.0f;                     ///< 基準の強さ
        float m_range = 6.0f;                         ///< 届く範囲（m）
        Vector3 m_color = Vector3(1.0f, 0.55f, 0.2f); ///< 光の色（見た目の色）
        float m_emberAmount = 1.0f;                   ///< 火の粉の多さ（0〜1）
        float m_flicker = 0.25f;                      ///< ちらつきの強さ（0〜1）
    };
} // namespace Engine
