#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "Engine/Render/RenderQueue.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class GameObject;
    class Mesh;
    class WetnessFlowResources;

    /// @brief 物ごとの「どれだけ濡れているか」（0〜1）を持つ標準の Component（濡れの仕組みの wt0・wt1）。
    /// @note  LateUpdate で、Scene の WetnessSystem（Scene::GetWetness）に、自分の原点（Transform のワールドの位置）の雨・雨よけの箱・濡らす箱・水面を問い、
    ///        上げる分（ComputeNextWetness）があれば濡れを上げ、無いフレームは乾く速さの分だけ下げる（どれも線形。雨の強さ 1・当たり方 1 なら、濡れ 0 から 1 まで
    ///        GetWettingTime 秒。浸かっていれば GetImmersionTime 秒。乾くのは 1 から 0 まで GetDryingTime 秒）。Game としぶきは AddWetness・SetWetness と
    ///        WetnessSystem::AddWetnessAt で上げる。動いている間（OnStart の後、無効にするまで）は WetnessSystem に登録する（しぶきが探す）。
    ///        描くときは、この GameObject と子孫の MeshRenderer が、自分か一番近い祖先の Wetness の値を物の表（ObjectData::m_wetness）に書く
    ///        （FindWetnessFor）。無効の Wetness と、OnStart の前の物は 0 として描く。見え方は材質の濡れの欄（Material::SetWetnessResponse）と、
    ///        標準のシェーダーの SurfaceWetness.hlsli の式で決まる。
    ///        流れ（SetFlowEnabled。濡れの仕組みの wt2）を on にすると、同じ GameObject の MeshRenderer の Mesh の頂点ごとに水を持ち、毎フレーム、今の姿勢の
    ///        ワールドの高さで高い頂点から低い頂点へ流す（WetnessFlowItem を積み、WetnessFlowPass が GPU で計算する。スキンの物は、同じ GameObject の Animator の
    ///        スキンの行で動かす）。頂点の水は、雨（上を向く頂点ほど多い）・水面より下の頂点・濡らす箱・しぶき（半径の中の頂点）で上がり、物の濡れと
    ///        大きい方で描く（MeshRenderer が物の表の ObjectData::m_vertexWaterSrvIndex に番号を入れる）。子孫の MeshRenderer には流れない（流したい Mesh の
    ///        GameObject に Wetness を付ける）。
    class Wetness final : public Component, public IRenderable {
    public:
        Wetness();
        ~Wetness() override;

        /// @brief 欄の表（濡れ、雨で濡れきる秒、乾ききる秒、浸かって濡れきる秒、雨の当たり方、乾くか、流れ、流れの速さ。インスペクター、コードとしてコピー、保存に使う。エンジン化の E1）。
        static void Describe(TypeBuilder<Wetness>& t);

        /// @brief 濡れ（0〜1）を書く（外の値は 0〜1 に収める。有限でなければ、アサートで止め、受け付けない）。
        void SetWetness(float wetness);
        [[nodiscard]] float GetWetness() const { return m_wetness; }

        /// @brief 濡れに amount を足す（負なら乾かす。結果は 0〜1 に収める。有限でなければ、アサートで止め、受け付けない）。
        void AddWetness(float amount);

        /// @brief 雨の強さ 1・当たり方 1 で、濡れ 0 から 1 になるまでの秒（0 より大きい有限の値。既定 20 秒）。
        void SetWettingTime(float seconds);
        [[nodiscard]] float GetWettingTime() const { return m_wettingTime; }

        /// @brief 濡れ 1 から 0 まで乾く秒（0 より大きい有限の値。既定 90 秒）。
        void SetDryingTime(float seconds);
        [[nodiscard]] float GetDryingTime() const { return m_dryingTime; }

        /// @brief 雨の当たり方（0〜1。0 は雨で濡れない（屋根の下の物、水の中の物）、1 は全部当たる。既定 1）。
        void SetRainExposure(float exposure);
        [[nodiscard]] float GetRainExposure() const { return m_rainExposure; }

        /// @brief 時間で乾くか（既定 true。false なら、雨と AddWetness・SetWetness の分だけ変わる。見本の濡れたままの物と、Game が自分で乾かす物に使う）。
        void SetDryingEnabled(bool isEnabled) { m_isDryingEnabled = isEnabled; }
        [[nodiscard]] bool IsDryingEnabled() const { return m_isDryingEnabled; }

        /// @brief 水に浸かって（原点が水面より下）濡れきる秒（0 より大きい有限の値。既定 0.5 秒）。
        void SetImmersionTime(float seconds);
        [[nodiscard]] float GetImmersionTime() const { return m_immersionTime; }

        /// @brief deltaTime 秒進めた後の濡れを求める（LateUpdate と同じ式。テスト用）。上げる分は「雨の強さ × 当たり方 / 濡れきる秒 + 濡らす箱の毎秒の濡れ +
        ///        （浸かっていれば）1 / 浸かって濡れきる秒」で、0 より大きければ上げ、0 なら乾く（乾く印のときだけ）。
        /// @param rainIntensity 雨の強さ（0〜1。雨よけの箱の中なら、呼ぶ側が 0 を渡す）
        /// @param volumeRate    濡らす箱の毎秒の濡れの和（WetnessSystem::SumVolumeWettingRate。0 以上）
        /// @param isImmersed    原点が水面より下か
        [[nodiscard]] float ComputeNextWetness(float rainIntensity, float volumeRate, bool isImmersed, float deltaTime) const;

        /// @brief object から親へたどって最初に見つかった Wetness の濡れ（どこにも無ければ 0）。MeshRenderer::Submit が描く要求に入れる。
        /// @note  最初に見つかった Wetness が無効か OnStart の前なら、その上の祖先へは進まずに 0 を返す（子に無効の Wetness を付けると、親が濡れても濡れない）。
        [[nodiscard]] static float FindWetnessFor(const GameObject& object);

        /// @brief 頂点ごとの水と流れを使うか（既定 false。濡れの仕組みの wt2）。
        void SetFlowEnabled(bool isEnabled) { m_isFlowEnabled = isEnabled; }
        [[nodiscard]] bool IsFlowEnabled() const { return m_isFlowEnabled; }

        /// @brief 流れの速さ（傾き 1 の辺で、1 秒に渡す水の割合。0 以上の有限の値。既定 3）。
        void SetFlowRate(float rate);
        [[nodiscard]] float GetFlowRate() const { return m_flowRate; }

        /// @brief しぶきを受ける（WetnessSystem::AddWetnessAt が、動いている全部の Wetness に呼ぶ）。原点が半径の中なら物の濡れに足し、流れが on なら、半径の中の
        ///        頂点にも次の流れの計算で足す（1 フレームに kWetnessFlowMaxSplashes まで。超えた分は頂点には足さない）。
        /// @return 原点が半径の中で、物の濡れに足したら true
        bool ReceiveSplash(const Vector3& center, float radius, float amount);

        /// @brief 頂点の水のバッファの SRV の枡の番号（流れが on で、動いていて、GPU の初めの計算が済んでいれば。ほかは 0）。MeshRenderer が物の表に入れる。
        [[nodiscard]] std::uint32_t GetVertexWaterSrvIndex() const;

        /// @brief 流れの下の向きのバッファの SRV の枡の番号（GetVertexWaterSrvIndex が 0 でないときだけ。ほかは 0）。MeshRenderer が物の表に入れる（筋と水滴の向き。wt3）。
        [[nodiscard]] std::uint32_t GetFlowDownSrvIndex() const;

        /// @brief 流れの Mesh（同じ GameObject の MeshRenderer の Mesh。無ければ nullptr）。MeshRenderer が、描く段の Mesh が同じときだけ頂点の水を使う。
        [[nodiscard]] const Mesh* FindFlowMesh() const;

        /// @brief 流れが on なら、頂点の水を 1 フレーム進める要求（WetnessFlowItem）を積む。
        void Submit(RenderQueue& queue) const override;

        void LateUpdate(float deltaTime) override;

    protected:
        /// @brief Scene の WetnessSystem に登録する・外す（しぶきの AddWetnessAt が探す列）。初めて動くときは OnEnable が呼ばれないので OnStart でも登録し、
        ///        Scene を下ろすときは OnDisable が呼ばれないので OnDestroy でも外す。
        void OnStart() override;
        void OnEnable() override;
        void OnDisable() override;
        void OnDestroy() override;

    private:
        float m_wetness = 0.0f;                                ///< 濡れ（0〜1）
        float m_wettingTime = 20.0f;                           ///< 雨で濡れきる秒
        float m_dryingTime = 90.0f;                            ///< 乾ききる秒
        float m_rainExposure = 1.0f;                           ///< 雨の当たり方（0〜1）
        float m_immersionTime = 0.5f;                          ///< 水に浸かって濡れきる秒
        bool m_isDryingEnabled = true;                         ///< 時間で乾くか
        bool m_isFlowEnabled = false;                          ///< 頂点ごとの水と流れを使うか（wt2）
        float m_flowRate = 3.0f;                               ///< 流れの速さ（wt2）
        std::unique_ptr<WetnessFlowResources> m_flowResources; ///< 頂点の水の GPU のバッファ（流れを on にして初めて積むときに作る。wt2）
        /// 次に積む流れの要求の値（LateUpdate が書き、Submit が写して積み、時間としぶきを 0 に戻す。Debug の停止の間は LateUpdate が呼ばれないので、同じ時間で流し
        /// 続けないため。外から見える値ではない。CPP-CON-002。wt2）
        mutable WetnessFlowItem m_flowItem;
        std::array<Vector4, kWetnessFlowMaxSplashes> m_pendingSplashes{}; ///< 次の LateUpdate で流れの要求に入れるしぶき（wt2）
        std::array<float, kWetnessFlowMaxSplashes> m_pendingSplashAmounts{};
        std::uint32_t m_pendingSplashCount = 0;
    };
} // namespace Engine
