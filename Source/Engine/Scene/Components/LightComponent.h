#pragma once

#include <cstdint>
#include <memory>
#include <utility>

#include "Engine/Render/ShadowTechnique.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    struct LightData;
    struct PunctualLightData;
    class Texture;

    /// @brief 光の種類（LightComponent とだけ使う型なので、ここに置く）。
    enum class LightType : std::uint8_t {
        Directional, ///< 平行光源（既定）。向きだけを持ち、場所によらず同じ光。影を落とす
        Point,       ///< 点光源。位置から全部の向きへ、届く範囲まで光る。影は SetPunctualShadowEnabled で落とす（既定 off）
        Spot,        ///< スポット。位置から前の向きの円錐へ、届く範囲まで光る。影は SetPunctualShadowEnabled で落とす（既定 off）。模様は SetCookie
    };

    /// @brief 光（平行光源、点光源、スポット。種類は SetType）。光が進む向きは GameObject の Transform の前（+Z）、点光源とスポットの位置は Transform の位置。
    /// @note  Scene は、動いている Directional のうち最初の 1 つを平行光源にし、動いている Point と Spot を全部集める（場面に置く数の上限は無い。9e5a）。
    ///        RenderSystem が、視点ごとに、届く光だけに絞る（視錐台の外の光と、遠すぎる光を外す。1 つの視点で使うのは 4,096 個まで。超えたら、
    ///        カメラに近い光を残して、最初のフレームに Warn を 1 回。PunctualLightCulling.h）。LightComponent が動いているのに Directional が無い場面は、
    ///        平行光源の光と環境光を 0 にする（置いた光だけで照らす。LightComponent が 1 つも無い場面は、既定の白い光）。
    ///        環境光の色もここで持つ（Directional のときだけ使う）。
    ///        影（既定で落とす）は、平行光源だけが、カメラから影の距離までを段（カスケード）に分けたシャドウマップで付ける（ShadowPass が描き、
    ///        Lit・Toon・Pbr・MToon が読む）。点光源とスポットは影を落とさず、物を通り抜けて当たる。どの物が落とし、受けるかは MeshRenderer の印で決める。
    ///        影の付け方を RayTraced にすると、シャドウマップの代わりに、Lit・Toon・Pbr・MToon が光の向きへの影線を RayQuery で問い合わせる（DXR の段 1.1 以上の GPU だけ。
    ///        無い GPU では、RenderSystem が Warn を 1 回出してシャドウマップで描く。影の距離、強さ、法線のずらしは同じ値を使い、段の数と深度のずらしは使わない。7c）。
    class LightComponent final : public Component {
    public:
        LightComponent();
        ~LightComponent() override;

        /// @brief 欄の表（種類、色、強さ、範囲、2 つの角度、遠くで薄めるか、範囲の線を出すか、環境光の色、影の 7 つ。種類で出す欄が変わる。インスペクター、
        ///        コードとしてコピー、保存に使う。エンジン化の E1。遠くで薄めるかと範囲の線を出すかは 9e5a）。
        static void Describe(TypeBuilder<LightComponent>& t);

        /// @brief 光の色（強さを掛ける前）。
        void SetColor(const Vector3& color) { m_color = color; }
        [[nodiscard]] const Vector3& GetColor() const { return m_color; }

        /// @brief 光の強さ（色に掛ける）。
        void SetIntensity(float intensity) { m_intensity = intensity; }
        [[nodiscard]] float GetIntensity() const { return m_intensity; }

        /// @brief 光の種類（既定 Directional）。
        void SetType(LightType type) { m_type = type; }
        [[nodiscard]] LightType GetType() const { return m_type; }

        /// @brief 点光源とスポットの届く範囲（m。0 より大きい有限の値。既定 10）。範囲の外は光らない（範囲の近くで、なめらかに 0 へ落ちる）。
        ///        範囲の外と有限でない値はアサートで、値を変えない。
        void SetRange(float range);
        [[nodiscard]] float GetRange() const { return m_range; }

        /// @brief スポットの外側の全角（ラジアン。0 より大きく π より小さい。既定 30 度）。この円錐の外は光らない。
        ///        範囲の外と有限でない値はアサートで、値を変えない。
        void SetSpotAngle(float angle);
        [[nodiscard]] float GetSpotAngle() const { return m_spotAngle; }

        /// @brief スポットの内側の全角（ラジアン。0 以上 π より小さい。既定 20 度）。この円錐の中は角度で暗くならず、外側までなめらかに暗くなる。
        ///        外側より大きければ、外側の所で硬い縁になる。範囲の外と有限でない値はアサートで、値を変えない。
        void SetSpotInnerAngle(float angle);
        [[nodiscard]] float GetSpotInnerAngle() const { return m_spotInnerAngle; }

        /// @brief 点光源とスポットを、カメラから遠いときに薄めて外すか（既定 true。9e5a）。true の光は、カメラからの距離が「範囲の 100 倍」を超えたら
        ///        薄まり始め、120 倍で消える（遠くの小さい光が、広い景色で重くならないように。範囲 10 m の光は 1,000 m 先から）。遠くからでも
        ///        照らされた所を見せたい光（大きな灯台など）は false にする。
        void SetDistanceFadeEnabled(bool isEnabled) { m_isDistanceFadeEnabled = isEnabled; }
        [[nodiscard]] bool IsDistanceFadeEnabled() const { return m_isDistanceFadeEnabled; }

        /// @brief デバッグの線（点光源の範囲の球、スポットの円錐）を出すか（既定 true。Debug 構成でだけ効く）。光をたくさん置く場面で、線が多すぎるときに
        ///        false にする（デバッグの線は 1 フレームに DebugDraw::kMaxLineCount 本までで、点光源 1 個の球が 96 本を使う）。
        void SetDebugLinesEnabled(bool isEnabled) { m_isDebugLinesEnabled = isEnabled; }
        [[nodiscard]] bool IsDebugLinesEnabled() const { return m_isDebugLinesEnabled; }

        /// @brief 点光源とスポットが影を落とすか（既定 false。9e5b）。平行光源の「影を落とす」（SetShadowCastingEnabled。既定 true）とは別の口と欄。
        ///        影の絵の枠（16 個）を、画面での大きさ（範囲 ÷ カメラからの距離）の大きい順に配り、もらえなかった光は影なしで照らす（Warn を 1 回）。
        ///        スポットは 1 枠、点光源は 6 枠（6 面）を使う。平行光源では効かない。
        void SetPunctualShadowEnabled(bool isEnabled) { m_isPunctualShadowEnabled = isEnabled; }
        [[nodiscard]] bool IsPunctualShadowEnabled() const { return m_isPunctualShadowEnabled; }

        /// @brief スポットの光の模様（クッキー。既定 nullptr = 模様なし。9e5b の b④）。2D のテクスチャを、外側の角度の円がテクスチャの縁に内接するように映し、
        ///        光の色に掛ける（色の付いた模様もそのまま使う。円の外は端の画素を伸ばす。ミップ 0 だけを読む）。点光源と平行光源では効かない。
        ///        影を落とさないスポットにも付く（影の枠は使わず、行列の記録だけをもらう。模様だけの光は 1 つの視点に 16 個まで。足りない光は模様なしで照らし、Warn を 1 回）。
        void SetCookie(std::shared_ptr<Texture> cookie) { m_cookie = std::move(cookie); }
        [[nodiscard]] const std::shared_ptr<Texture>& GetCookie() const { return m_cookie; }

        /// @brief 環境光の色。
        void SetAmbientColor(const Vector3& ambientColor) { m_ambientColor = ambientColor; }
        [[nodiscard]] const Vector3& GetAmbientColor() const { return m_ambientColor; }

        /// @brief 影を落とすか（既定 true）。
        void SetShadowCastingEnabled(bool isEnabled) { m_isShadowCastingEnabled = isEnabled; }
        [[nodiscard]] bool IsShadowCastingEnabled() const { return m_isShadowCastingEnabled; }

        /// @brief 影を付ける、カメラからの深さ（m。既定 20）。0 より大きい有限の値（ほかはアサートで、値を変えない）。
        void SetShadowDistance(float distance);
        [[nodiscard]] float GetShadowDistance() const { return m_shadowDistance; }

        /// @brief レイの影のフレームで、草木の影（影の絵）を付ける、カメラからの深さ（m。既定 0 = 影の距離と同じ）。0 か、0 より大きい有限の値（ほかはアサートで、値を変えない）。
        ///        影の距離より遠い値は、影の距離で切る。影の絵のフレーム（ShadowMap か、RayQuery の無い GPU）では使わない（草木も影の距離まで）。T1 の形 M
        void SetVegetationShadowDistance(float distance);
        [[nodiscard]] float GetVegetationShadowDistance() const { return m_vegetationShadowDistance; }

        /// @brief 影の強さ（0〜1。既定 1。影の所の光を 1 − 強さ まで下げる）。範囲の外と有限でない値はアサートで、値を変えない。
        void SetShadowStrength(float strength);
        [[nodiscard]] float GetShadowStrength() const { return m_shadowStrength; }

        /// @brief 影の段（カスケード）の数（1〜kMaxShadowCascadeCount。既定 4）。範囲の外はアサートで、値を変えない。
        void SetShadowCascadeCount(std::uint32_t count);
        [[nodiscard]] std::uint32_t GetShadowCascadeCount() const { return m_shadowCascadeCount; }

        /// @brief 比べる深度のずらし（影の絵の 1 テクセルの大きさを単位にする。既定 1）。0 以上の有限の値（ほかはアサートで、値を変えない）。
        ///        大きいと影が物から離れて浮き、小さいと自分の影の縞（にきび）が出る。
        void SetShadowDepthBias(float bias);
        [[nodiscard]] float GetShadowDepthBias() const { return m_shadowDepthBias; }

        /// @brief 受ける位置を法線の向きにずらす量（テクセルの大きさを単位にする。既定 1）。0 以上の有限の値（ほかはアサートで、値を変えない）。
        void SetShadowNormalBias(float bias);
        [[nodiscard]] float GetShadowNormalBias() const { return m_shadowNormalBias; }

        /// @brief 影の付け方（既定 ShadowTechnique::ShadowMap。7c）。
        void SetShadowTechnique(ShadowTechnique technique) { m_shadowTechnique = technique; }
        [[nodiscard]] ShadowTechnique GetShadowTechnique() const { return m_shadowTechnique; }

        /// @brief 影の段の数の上限（ShadowPass のアトラスの枠の数）。
        static constexpr std::uint32_t kMaxShadowCascadeCount = 4;

        /// @brief 今の Transform から描画のライトの情報（平行光源の値と環境光。点光源とスポットの値は BuildPunctualLightData）を作る。Directional のときに使う。
        [[nodiscard]] LightData BuildLightData() const;

        /// @brief 今の Transform から、点光源かスポットの描画の値を作る（位置、前の向き、色 × 強さ、範囲、遠くで薄めるか。スポットは cos(外側 / 2) と
        ///        cos(内側 / 2)、点光源は角度で暗くならない −2 と −1）。Point と Spot のときに使う。
        [[nodiscard]] PunctualLightData BuildPunctualLightData() const;

    private:
#if ENGINE_DEBUG_TOOLS
        /// @brief Directional のときだけ、確かめ用の「影の段を色で見る」を出す（値の欄は欄の表 Describe が出す。保存しない。コピーの行にも出さない。エンジン化の E1）。
        void OnDebugGui(IDebugGui& gui) override;

        /// @brief 点光源は範囲の球、スポットは外側の円錐と範囲の球の重なり（円、頂点から円への 4 本、球の帽子の 2 つの弧）を、光の色で積む。
        ///        平行光源と、SetDebugLinesEnabled(false) の光は、何も積まない。
        void OnDebugDraw(DebugDraw& draw) const override;
#endif

        Vector3 m_color = Vector3::One();
        float m_intensity = 1.0f;
        LightType m_type = LightType::Directional;
        float m_range = 10.0f;
        float m_spotAngle = Math::ToRadians(30.0f);
        float m_spotInnerAngle = Math::ToRadians(20.0f);
        bool m_isDistanceFadeEnabled = true;
        bool m_isDebugLinesEnabled = true;
        bool m_isPunctualShadowEnabled = false;
        std::shared_ptr<Texture> m_cookie; ///< スポットの光の模様（9e5b の b④）
        Vector3 m_ambientColor = { 0.2f, 0.2f, 0.25f };
        bool m_isShadowCastingEnabled = true;
        float m_shadowDistance = 20.0f;
        float m_vegetationShadowDistance = 0.0f;
        float m_shadowStrength = 1.0f;
        std::uint32_t m_shadowCascadeCount = kMaxShadowCascadeCount;
        ShadowTechnique m_shadowTechnique = ShadowTechnique::ShadowMap;
        float m_shadowDepthBias = 1.0f;
        float m_shadowNormalBias = 1.0f;
#if ENGINE_DEBUG_TOOLS
        bool m_shouldShowShadowCascades = false; ///< 段ごとに色を付ける（インスペクターの欄だけで変える、確かめ用）
#endif
    };
} // namespace Engine
