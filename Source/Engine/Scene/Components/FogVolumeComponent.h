#pragma once

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    struct FogVolumeData;

    /// @brief 置いた場所の霧の箱（天気の見た目の w3。川霧、滝の周り、森の境の霧）。GameObject の Transform の箱（ローカルの中心 0、大きさ GetSize）の中に霧を置く。
    /// @note  動いている間（OnStart の後、無効にするまで）、Scene::CollectRender が描く入力（RenderFrame::m_fog）に入れる。箱は Transform の回転と大きさに従う。
    ///        霧の色は、高さの霧と同じ色（WeatherSystem::SetFogTint）。メインの視点で、カメラに近い kMaxFogVolumes 個まで描く（ShaderConstants.h）。
    ///        濃さは箱の底で GetDensity、上へ GetHeightFalloff で薄くなり、縁は GetEdgeSoftness の幅で 0 へ薄くなる（線と箱の交わりの真ん中の点で決める簡易の形）。
    class FogVolumeComponent final : public Component {
    public:
        FogVolumeComponent();
        ~FogVolumeComponent() override;

        /// @brief 欄の表（大きさ、濃さ、縁のやわらかさ、上への落ち方。インスペクター、コードとしてコピー、保存に使う）。
        static void Describe(TypeBuilder<FogVolumeComponent>& t);

        /// @brief 箱のローカルの大きさ（m。各軸 0 より大きい有限の値。既定 10 × 4 × 10。Transform の大きさを、さらに掛ける）。
        void SetSize(const Vector3& size);
        [[nodiscard]] const Vector3& GetSize() const { return m_size; }

        /// @brief 濃さ（箱の底での、1 m あたりの消える割合。0〜1 の有限の値。既定 0.05 で、20 m 進むと約 37 % が残る）。
        void SetDensity(float density);
        [[nodiscard]] float GetDensity() const { return m_density; }

        /// @brief 縁のやわらかさ（0〜1。箱の半分の大きさに比べた、縁で薄くなる幅。0 なら縁まで同じ濃さ。既定 0.5）。
        void SetEdgeSoftness(float softness);
        [[nodiscard]] float GetEdgeSoftness() const { return m_edgeSoftness; }

        /// @brief 上への落ち方（1/m。0〜10 の有限の値。箱の底から 1 m 上がるごとに exp(-落ち方) 倍。既定 0.3。0 なら高さで変わらない）。
        void SetHeightFalloff(float falloff);
        [[nodiscard]] float GetHeightFalloff() const { return m_heightFalloff; }

        /// @brief 描く入力の箱を作る（Scene::CollectRender が呼ぶ）。Transform の行列が逆にできなければ false。
        [[nodiscard]] bool BuildFogVolumeData(FogVolumeData& out) const;

#if ENGINE_DEBUG_TOOLS
        /// @brief 箱の辺を描く（薄い灰色）。
        void OnDebugDraw(DebugDraw& draw) const override;
#endif

    private:
        Vector3 m_size = Vector3(10.0f, 4.0f, 10.0f); ///< 箱のローカルの大きさ（m）
        float m_density = 0.05f;                      ///< 濃さ（1/m）
        float m_edgeSoftness = 0.5f;                  ///< 縁のやわらかさ（0〜1）
        float m_heightFalloff = 0.3f;                 ///< 上への落ち方（1/m）
    };
} // namespace Engine
