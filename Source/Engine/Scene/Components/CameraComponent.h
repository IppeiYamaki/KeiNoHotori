#pragma once

#include <cstdint>

#include "Engine/Render/AutoExposure.h"
#include "Engine/Render/ToneMappingMode.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    struct RenderView;

    /// @brief GameObject の Transform の位置と向きから、描画のカメラを作る。
    /// @note  Scene は、有効なもののうち優先度が最大の 1 つを使う。前（+Z）を向き、上（+Y）を上にする。
    ///        平行投影と、描画先の切り替えは、要るときに足す。
    class CameraComponent final : public Component {
    public:
        CameraComponent();
        ~CameraComponent() override;

        /// @brief 欄の表（画角、近い面と遠い面、背景の色、優先度、ブルーム、出口の色、遮蔽。インスペクター、コードとしてコピー、保存に使う。エンジン化の E1）。
        static void Describe(TypeBuilder<CameraComponent>& t);

        /// @brief 縦の画角（度）と、近い面と遠い面の、既定の値（Debug の Scene の窓が、カメラの無い場面の編集用の視点に使う。8c-2）。
        static constexpr float kDefaultFieldOfViewDegrees = 60.0f;
        static constexpr float kDefaultNearZ = 0.1f;
        static constexpr float kDefaultFarZ = 1000.0f;

        /// @brief 縦の画角（ラジアン）。
        void SetFieldOfView(float fieldOfView) { m_fieldOfView = fieldOfView; }
        [[nodiscard]] float GetFieldOfView() const { return m_fieldOfView; }

        /// @brief 描く距離の範囲（0 < nearZ < farZ）。
        void SetClipPlanes(float nearZ, float farZ);
        [[nodiscard]] float GetNearZ() const { return m_nearZ; }
        [[nodiscard]] float GetFarZ() const { return m_farZ; }

        /// @brief 描く前に画面を塗る色。
        void SetClearColor(const Vector4& clearColor) { m_clearColor = clearColor; }
        [[nodiscard]] const Vector4& GetClearColor() const { return m_clearColor; }

        /// @brief ブルーム（明るい所を周りへにじませるポストエフェクト）を使うか。既定 false（使わないカメラの絵は変わらない）。
        void SetBloomEnabled(bool isEnabled) { m_isBloomEnabled = isEnabled; }
        [[nodiscard]] bool IsBloomEnabled() const { return m_isBloomEnabled; }

        /// @brief ブルームの閾値（有限で 0 以上。既定 1）。色の RGB の最大が閾値を超えた分だけが光る（1 は 8 ビットの白。使えない値はアサートし、置かない）。
        void SetBloomThreshold(float threshold);
        [[nodiscard]] float GetBloomThreshold() const { return m_bloomThreshold; }

        /// @brief ブルームの強さ（有限で 0 以上。既定 0.5）。合成でブルームに掛ける（使えない値はアサートし、置かない）。
        void SetBloomIntensity(float intensity);
        [[nodiscard]] float GetBloomIntensity() const { return m_bloomIntensity; }

        /// @brief ブルームのやわらかい膝の幅（0〜1 の有限の値。既定 0 で硬い閾値）。閾値 × この値の幅で、閾値の少し下から光り始め、明るい所の縁が
        ///        なだらかになる（使えない値はアサートし、置かない）。
        void SetBloomSoftKnee(float softKnee);
        [[nodiscard]] float GetBloomSoftKnee() const { return m_bloomSoftKnee; }

        /// @brief 出口の曲線（トーンマップ）の方式（既定 ToneMappingMode::None で、1 を超える値は切るだけ。9e1）。合成が、露出を掛けた場面の色に掛ける
        ///        （Shoulder は肩の始まりより明るい所を 1 へ近づくように縮め、Filmic は有理式の S 字。範囲の外の値はアサートし、置かない）。
        void SetToneMappingMode(ToneMappingMode mode);
        [[nodiscard]] ToneMappingMode GetToneMappingMode() const { return m_toneMappingMode; }

        /// @brief 露出（有限で 0 以上。既定 1。9e1）。いつも効く倍率で、ブルームの抽出の閾値と比べる明るさと、出口の曲線の前の場面の色に掛ける
        ///        （使えない値はアサートし、置かない）。
        void SetExposure(float exposure);
        [[nodiscard]] float GetExposure() const { return m_exposure; }

        /// @brief 肩の曲線の始まり（0〜1 の有限の値。既定 0.8）。方式が Shoulder のとき、これ以下の色は変えず、それより明るい色を 1 へ近づくように縮める
        ///        （1 なら 1 で切るだけ。使えない値はアサートし、置かない）。
        void SetToneMappingShoulderStart(float shoulderStart);
        [[nodiscard]] float GetToneMappingShoulderStart() const { return m_toneMappingShoulderStart; }

        /// @brief 彩度（有限で 0 以上。既定 1 で元の色、0 で灰色、1 より大きいと濃くなる）。合成のトーンマップの後に、BT.601 の重みの灰色と混ぜる
        ///        （1 でなければポストエフェクトが on になる。使えない値はアサートし、置かない）。
        void SetSaturation(float saturation);
        [[nodiscard]] float GetSaturation() const { return m_saturation; }

        /// @brief 粒（フィルムグレイン）の強さ（有限で 0 以上。既定 0 で粒なし）。合成で、画面に固定の -1〜1 の乱数 × 強さを色に足す（時間では動かない。
        ///        0 でなければポストエフェクトが on になる。使えない値はアサートし、置かない）。
        void SetFilmGrain(float filmGrain);
        [[nodiscard]] float GetFilmGrain() const { return m_filmGrain; }

        /// @brief 出口のガンマ（有限で 0 より大きい。既定 1 で変えない）。合成で色を 1 / ガンマ 乗する（1 より大きいと暗い所が明るくなる。
        ///        1 でなければポストエフェクトが on になる。使えない値はアサートし、置かない）。
        void SetOutputGamma(float gamma);
        [[nodiscard]] float GetOutputGamma() const { return m_outputGamma; }

        /// @brief ディザ（8 ビットに丸める前に、画素の位置で決まる ±1 段の揺らぎを足して、なだらかな所の縞を消すポストエフェクト）を使うか。既定 false。
        void SetDitherEnabled(bool isEnabled) { m_isDitherEnabled = isEnabled; }
        [[nodiscard]] bool IsDitherEnabled() const { return m_isDitherEnabled; }

        /// @brief FXAA（合成の後に、輝度の差で縁を見つけて、縁のぎざぎざを和らげるポストエフェクト。1 px の輪郭線と細かい模様も少しぼける）を使うか。
        ///        既定 false。
        void SetFxaaEnabled(bool isEnabled) { m_isFxaaEnabled = isEnabled; }
        [[nodiscard]] bool IsFxaaEnabled() const { return m_isFxaaEnabled; }

        /// @brief 遮蔽（AO。場面の的の深度から、画素ごとに短い光線を DXR の専用のパイプラインで飛ばし、物の接する所と隅を暗くする。ポストエフェクトの前に
        ///        場面の色に掛ける）を使うか。既定 false。DXR の GPU が要り、無い GPU では RenderSystem が Warn を 1 回出して、off として描く（7c-2）。
        void SetAmbientOcclusionEnabled(bool isEnabled) { m_isAmbientOcclusionEnabled = isEnabled; }
        [[nodiscard]] bool IsAmbientOcclusionEnabled() const { return m_isAmbientOcclusionEnabled; }

        /// @brief AO の光線の長さ（m。有限で 0 より大きい。既定 1）。これより近い物だけが遮る（物の大きさの程度にすると、接する所と隅が暗くなる。
        ///        使えない値はアサートし、置かない）。
        void SetAmbientOcclusionRadius(float radius);
        [[nodiscard]] float GetAmbientOcclusionRadius() const { return m_ambientOcclusionRadius; }

        /// @brief AO で暗くする割合（0〜1 の有限の値。既定 1）。1 で遮られた所が黒まで、0 で変えない（使えない値はアサートし、置かない）。
        void SetAmbientOcclusionStrength(float strength);
        [[nodiscard]] float GetAmbientOcclusionStrength() const { return m_ambientOcclusionStrength; }

        /// @brief AO の画素ごとの光線の数（1〜16（PostEffectSettings::kMaxAmbientOcclusionRayCount）。既定 4）。多いほどなめらかで重い（使えない値はアサートし、置かない）。
        void SetAmbientOcclusionRayCount(std::uint32_t rayCount);
        [[nodiscard]] std::uint32_t GetAmbientOcclusionRayCount() const { return m_ambientOcclusionRayCount; }

        /// @brief 自動の露出（場面の明るさ（明るさの log2 の平均）を測って、中間の灰色に合う倍率へ、露出をゆっくり合わせる。手の露出に掛ける。9e5c）を使うか。
        ///        既定 false（off の間は、今の絵とビットまで同じ）。on にした最初のフレームは、すぐ合わせる。
        void SetAutoExposureEnabled(bool isEnabled) { m_isAutoExposureEnabled = isEnabled; }
        [[nodiscard]] bool IsAutoExposureEnabled() const { return m_isAutoExposureEnabled; }

        /// @brief 自動の露出の倍率の下限（0 より大きく 1 以下の有限の値。既定 0.125 = 3 段暗く）。使えない値はアサートし、置かない。
        void SetAutoExposureMinScale(float minScale);
        [[nodiscard]] float GetAutoExposureMinScale() const { return m_autoExposureMinScale; }

        /// @brief 自動の露出の倍率の上限（1 以上の有限の値。既定 8 = 3 段明るく）。暗い場面でも、これより明るくしない（夜が夜らしく暗いまま。
        ///        使えない値はアサートし、置かない）。
        void SetAutoExposureMaxScale(float maxScale);
        [[nodiscard]] float GetAutoExposureMaxScale() const { return m_autoExposureMaxScale; }

        /// @brief 明るくなる（倍率が上がる）速さ（0 以上の有限の値。既定 3。1 秒あたりの、倍率の log2 の差を縮める割合。0 ならすぐ合わせる。
        ///        使えない値はアサートし、置かない）。
        void SetAutoExposureSpeedUp(float speed);
        [[nodiscard]] float GetAutoExposureSpeedUp() const { return m_autoExposureSpeedUp; }

        /// @brief 暗くなる（倍率が下がる）速さ（同じ。既定 1）。
        void SetAutoExposureSpeedDown(float speed);
        [[nodiscard]] float GetAutoExposureSpeedDown() const { return m_autoExposureSpeedDown; }

        /// @brief 夜の青みの強さ（0〜1 の有限の値。既定 0 で色を変えない。9e5c）。合成で、露出の前の明るさが「始まる明るさ」より暗い所ほど、色を薄くして
        ///        青みの色へ寄せる（露出の前の明るさで決めるので、自動の露出が夜を明るくしても、夜の色は残る。使えない値はアサートし、置かない）。
        void SetNightTintStrength(float strength);
        [[nodiscard]] float GetNightTintStrength() const { return m_nightTintStrength; }

        /// @brief 夜の青みの色（見た目の色。既定 (0.6, 0.7, 1.0)）。寄せる先は、同じ明るさのこの色（明るさは変えない）。
        void SetNightTintColor(const Vector3& color) { m_nightTintColor = color; }
        [[nodiscard]] const Vector3& GetNightTintColor() const { return m_nightTintColor; }

        /// @brief 夜の青みが始まる明るさ（0 より大きい有限の値。既定 0.05）と、全部青みになる明るさ（同じ。既定 0.005。始まる明るさより暗くする。
        ///        その間は明るさの log2 でなめらかにつなぐ。使えない値はアサートし、置かない）。
        void SetNightTintStart(float luminance);
        [[nodiscard]] float GetNightTintStart() const { return m_nightTintStart; }
        void SetNightTintFull(float luminance);
        [[nodiscard]] float GetNightTintFull() const { return m_nightTintFull; }

        /// @brief 優先度。有効なカメラが複数あれば、大きいものを使う。
        void SetPriority(int priority) { m_priority = priority; }
        [[nodiscard]] int GetPriority() const { return m_priority; }

        /// @brief 今の Transform から描画のパラメーターを作る。
        /// @param aspect 描画先の幅 / 高さ
        [[nodiscard]] RenderView BuildView(float aspect) const;

    private:
#if ENGINE_DEBUG_TOOLS
        /// @brief 確かめ用の「ブルームだけを見る」と「AO だけを見る」を出す（値の欄は欄の表 Describe が出す。エンジン化の E1）。
        void OnDebugGui(IDebugGui& gui) override;
#endif

        float m_fieldOfView = Math::ToRadians(kDefaultFieldOfViewDegrees);
        float m_nearZ = kDefaultNearZ;
        float m_farZ = kDefaultFarZ;
        Vector4 m_clearColor = { 0.1f, 0.1f, 0.15f, 1.0f };
        int m_priority = 0;
        bool m_isBloomEnabled = false;
        float m_bloomThreshold = 1.0f;
        float m_bloomIntensity = 0.5f;
        float m_bloomSoftKnee = 0.0f;
        ToneMappingMode m_toneMappingMode = ToneMappingMode::None;
        float m_exposure = 1.0f;
        float m_toneMappingShoulderStart = 0.8f;
        float m_saturation = 1.0f;
        float m_filmGrain = 0.0f;
        float m_outputGamma = 1.0f;
        bool m_isDitherEnabled = false;
        bool m_isFxaaEnabled = false;
        bool m_isAmbientOcclusionEnabled = false;
        float m_ambientOcclusionRadius = 1.0f;
        float m_ambientOcclusionStrength = 1.0f;
        std::uint32_t m_ambientOcclusionRayCount = 4;
        bool m_isAutoExposureEnabled = false;
        float m_autoExposureMinScale = kDefaultAutoExposureMinScale;
        float m_autoExposureMaxScale = kDefaultAutoExposureMaxScale;
        float m_autoExposureSpeedUp = kDefaultAutoExposureSpeedUp;
        float m_autoExposureSpeedDown = kDefaultAutoExposureSpeedDown;
        float m_nightTintStrength = 0.0f;
        Vector3 m_nightTintColor = { 0.6f, 0.7f, 1.0f };
        float m_nightTintStart = 0.05f;
        float m_nightTintFull = 0.005f;
#if ENGINE_DEBUG_TOOLS
        bool m_shouldShowBloomOnly = false;            ///< ブルームだけを出す（インスペクターの欄だけで変える、確かめ用）
        bool m_shouldShowAmbientOcclusionOnly = false; ///< 遮蔽（AO）だけを白黒で出す（同じ）
#endif
    };
} // namespace Engine
