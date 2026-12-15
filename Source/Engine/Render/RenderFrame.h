#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Render/AutoExposure.h"
#include "Engine/Render/MaterialDebugView.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Render/ShadowTechnique.h"
#include "Engine/Render/ToneMappingMode.h"
#include "Engine/Utility/Math/ColorSpace.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"
#if ENGINE_DEBUG_TOOLS
#include "Engine/Render/DebugDraw.h"
#endif

namespace Engine {
    class MeshletCullDebug;

    /// @brief ポストエフェクトの設定（カメラごと。CameraComponent が RenderView に入れる）。場面は、効果と MSAA の有無によらず、いつも場面の的（16 ビットの浮動小数）に描き
    ///        （SceneTargetPass。9e1。的を作れないときだけ出力へ直に描く）、合成で「場面 + ブルーム → 露出 → 出口の曲線 → 彩度 → 粒 → ガンマ → ディザ」の順に
    ///        掛けて出力へ出す（FXAA が on なら、合成は 8 ビットの中間の的へ出し、FXAA が縁を和らげて出力へ出す。MSAA が 2 以上なら、合成の前に解決する。9aa）。
    ///        遮蔽（AO。7c-2）が on なら、場面の物を描いた後、合成の前に AmbientOcclusionPass が場面の的の深度から遮蔽を作って場面の色に掛ける。
    struct PostEffectSettings {
        /// @brief 遮蔽（AO）の画素ごとの光線の数の上限（HLSL の AO_MAX_RAY_COUNT と同じ。AmbientOcclusionPass.cpp の static_assert で合わせる）。
        static constexpr std::uint32_t kMaxAmbientOcclusionRayCount = 16;

        bool m_isBloomEnabled = false;                                 ///< ブルーム（明るい所を周りへにじませる）
        float m_bloomThreshold = 1.0f;                                 ///< RGB の最大がこれを超えた分だけが光る（1 は 8 ビットの白）
        float m_bloomIntensity = 0.5f;                                 ///< 合成でブルームに掛ける強さ
        float m_bloomSoftKnee = 0.0f;                                  ///< ブルームの抽出のやわらかい膝の幅（閾値に掛ける割合。0 なら硬い閾値）
        bool m_shouldShowBloomOnly = false;                            ///< ブルームだけを出す（Debug の確かめ用。CameraComponent のインスペクターの欄）
        ToneMappingMode m_toneMappingMode = ToneMappingMode::None;     ///< 出口の曲線の方式（露出を掛けた後に掛ける。9e1）
        float m_exposure = 1.0f;                                       ///< 露出（いつも効く。ブルームの抽出の閾値と比べる前と、出口の曲線の前に、場面の色に掛ける倍率。9e1）
        float m_toneMappingShoulderStart = 0.8f;                       ///< 肩の始まり（0〜1。これ以下の値は変えない。1 なら 1 で切るだけ。方式が Shoulder のときだけ使う）
        float m_saturation = 1.0f;                                     ///< 合成の彩度（1 で元の色、0 で灰色。トーンマップの後に掛ける）
        float m_filmGrain = 0.0f;                                      ///< 合成の粒の強さ（0 で粒なし。画面に固定の -1〜1 の乱数 × 強さを足す）
        float m_outputGamma = 1.0f;                                    ///< 合成の出口のガンマ（1 で変えない。1 / ガンマ 乗して、1 より大きいと明るくなる）
        bool m_isDitherEnabled = false;                                ///< ディザ（8 ビットに丸める前に、画素の位置で決まる ±1 段の揺らぎを足して、縞を消す）
        bool m_isFxaaEnabled = false;                                  ///< FXAA（合成の後に、輝度の差で縁を見つけて、縁のぎざぎざを和らげる）
        bool m_isAmbientOcclusionEnabled = false;                      ///< 遮蔽（AO。DXR の専用のパイプラインで、場面の的の深度から画素ごとに短い光線を飛ばし、物の接する所と隅を暗くする。
                                                                       ///< AmbientOcclusionPass。7c-2。対応していない GPU では、RenderSystem::Draw が Warn を 1 回出して、このフレームの欄を off にする）
        float m_ambientOcclusionRadius = 1.0f;                         ///< AO の光線の長さ（m。これより近い物だけが遮る）
        float m_ambientOcclusionStrength = 1.0f;                       ///< AO で暗くする割合（0〜1。1 で遮られた所が黒まで、0 で変えない）
        std::uint32_t m_ambientOcclusionRayCount = 4;                  ///< AO の画素ごとの光線の数（1〜kMaxAmbientOcclusionRayCount。多いほどなめらかで重い）
        bool m_shouldShowAmbientOcclusionOnly = false;                 ///< AO だけを白黒で出す（Debug の確かめ用。CameraComponent のインスペクターの欄）
        bool m_isAutoExposureEnabled = false;                          ///< 自動の露出（場面の明るさを測って、露出の倍率をゆっくり合わせる。手の露出に掛ける。9e5c。PostEffectPass）
        float m_autoExposureMinScale = kDefaultAutoExposureMinScale;   ///< 自動の露出の倍率の下限（0 より大きく 1 以下）
        float m_autoExposureMaxScale = kDefaultAutoExposureMaxScale;   ///< 自動の露出の倍率の上限（1 以上）
        float m_autoExposureSpeedUp = kDefaultAutoExposureSpeedUp;     ///< 明るくなる（倍率が上がる）速さ（1 秒あたりの、log2 の差を縮める割合。0 ならすぐ合わせる）
        float m_autoExposureSpeedDown = kDefaultAutoExposureSpeedDown; ///< 暗くなる（倍率が下がる）速さ（同じ）
        float m_nightTintStrength = 0.0f;                              ///< 夜の青みの強さ（0〜1。0 なら色を変えない。9e5c）
        Vector3 m_nightTintColor = { 0.6f, 0.7f, 1.0f };               ///< 青みの色（見た目の色。PostEffectPass が ToShaderColor で線形に直す。FW12-COL-001）
        float m_nightTintStart = 0.05f;                                ///< 夜の青みが始まる明るさ（露出の前の明るさ。これより暗い所から寄せ始める）
        float m_nightTintFull = 0.005f;                                ///< 全部青みになる明るさ（その間は明るさの log2 でなめらかにつなぐ）
    };

    /// @brief 手続きの空の設定（カメラごと。Scene::CollectRender が、カメラと同じ GameObject の SkyComponent の値を入れる）。m_isEnabled が false なら、
    ///        SkyPass は何もしない（背景は消す色の 1 色）。値は SkyComponent からだけ入れる（ここには値の既定を持たない。既定と範囲は SkyComponent にある）。
    ///        太陽の向きと色は持たない（SkyPass が LightData から作る）。
    struct SkySettings {
        static constexpr float kVolumetricCloudPeriod = 32.0f; ///< 体積の雲の模様の周期（m_cloudScale の何倍か。VolumetricClouds.hlsli と合わせる）
        bool m_isEnabled = false;
        float m_sunSize = 0.0f;                      ///< 太陽の大きさ（範囲は SkyComponent::SetSunSize。大きいほど太陽の円が広がる）
        float m_sunSizeConvergence = 0.0f;           ///< 太陽の集まり（範囲は SkyComponent::SetSunSizeConvergence。大きいほど太陽の円が小さい）
        float m_atmosphereThickness = 0.0f;          ///< 大気の厚さ（範囲は SkyComponent::SetAtmosphereThickness。Rayleigh の散乱の強さ）
        Vector3 m_skyTint;                           ///< 色味（範囲は SkyComponent::SetSkyTint。散乱の波長をずらす）
        Vector3 m_groundColor;                       ///< 地平線より下の地面の色（ガンマの値。範囲は SkyComponent::SetGroundColor）
        float m_exposure = 0.0f;                     ///< 空と地面の色に掛ける露出（範囲は SkyComponent::SetExposure。太陽には掛けない）
        bool m_isEnvironmentLightingEnabled = false; ///< 空から作る環境の光（SkyComponent::SetEnvironmentLightingEnabled。9e1c）
        float m_environmentIntensity = 0.0f;         ///< 環境の光の強さ（範囲は SkyComponent::SetEnvironmentIntensity。0 なら使わない。9e1c）
        float m_atmosphereRayleighScale = 0.0f;      ///< Rayleigh の散乱の倍率（範囲は SkyComponent::SetAtmosphereRayleighScale）
        float m_atmosphereMieScale = 0.0f;           ///< Mie の散乱と吸収の倍率（範囲は SkyComponent::SetAtmosphereMieScale）
        float m_atmosphereOzoneScale = 0.0f;         ///< オゾンの吸収の倍率（範囲は SkyComponent::SetAtmosphereOzoneScale）
        float m_planetRadius = 6360.0f;              ///< 惑星の半径（km。範囲は SkyComponent::SetPlanetRadius。空が on のときだけ読む）
        // 太陽・月・星（9e2w の a④）
        bool m_hasSunDirection = false;              ///< true なら m_sunDirection を太陽にする（false なら平行光源の逆向き）
        Vector3 m_sunDirection;                      ///< 太陽へ向かう向き（長さ 1）
        bool m_isMoonEnabled = false;                ///< 月を出すか（on の間だけ月の散乱の表を作る）
        Vector3 m_moonDirection;                     ///< 月へ向かう向き（長さ 1）
        float m_moonIntensity = 0.0f;                ///< 月の明るさの倍率（範囲は SkyComponent::SetMoonIntensity）
        float m_starIntensity = 0.0f;                ///< 星の明るさの倍率（範囲は SkyComponent::SetStarIntensity）
        float m_starRotation = 0.0f;                 ///< 星の回りの角（ラジアン）
        float m_hazeDistanceScale = 0.0f;            ///< 霞の距離の倍率（範囲は SkyComponent::SetHazeDistanceScale。0 なら霞を掛けない。空が on のときだけ読む。a⑤）
        // 雲の層（9e2w の b）。雲の量が 0 なら、雲の絵も層の計算も影も無い
        bool m_areVolumetricCloudsEnabled = false;   ///< 空を体積の雲で描くか（9e2w の d。使えない GPU では 2D の層で描く）
        bool m_isStormCloudEnabled = false;          ///< 体積の雲に積乱雲を足すか
        float m_cloudLayerDepth = 0.0f;              ///< 体積の雲の厚み（km。範囲は SkyComponent::SetCloudLayerDepth）
        float m_cloudCoverage = 0.0f;                ///< 雲の量（0〜1。範囲は SkyComponent::SetCloudCoverage）
        float m_cloudHeight = 0.0f;                  ///< 雲の層の高さ（m。大気の高さ。ワールドの y = 0 は高さ kAtmosphereBaseViewAltitudeKm）
        float m_cloudThickness = 0.0f;               ///< 雲の厚さ（明暗の強さ。範囲は SkyComponent::SetCloudThickness）
        float m_cloudScale = 0.0f;                   ///< 雲の模様の 1 枚の幅（km。範囲は SkyComponent::SetCloudScale）
        float m_cloudOffsetX = 0.0f;                 ///< 風で流れたずれ（km。模様の幅で巻き戻してある）
        float m_cloudOffsetZ = 0.0f;
        double m_volumetricCloudOffsetX = 0.0;       ///< 体積の雲の、風で流れたずれ（km。模様の幅 × kVolumetricCloudPeriod で巻き戻してある）
        double m_volumetricCloudOffsetZ = 0.0;
        float m_cloudShadowStrength = 0.0f;          ///< 雲の影の強さ（0〜1。範囲は SkyComponent::SetCloudShadowStrength）
    };

    /// @brief カメラ 1 つ分の描画のパラメーター。
    struct RenderView {
        Matrix m_view;
        Matrix m_projection;
        Vector3 m_position;
        std::array<float, 4> m_clearColor = { 0.1f, 0.1f, 0.15f, 1.0f };
        PostEffectSettings m_postEffects; ///< カメラの無い場面は全部 off
        SkySettings m_sky;                ///< カメラの無い場面と、SkyComponent の無いカメラは off
        bool m_hasCamera = false;         ///< カメラで作ったか（Scene::CollectRender が立てる。カメラの無い場面と最初のフレームは false。CameraComponent::BuildView が返す値は false のまま）
        /// 材質の値を色で見る表示（Debug の編集用の視点だけが読む。Scene の窓の「表示」の一覧。メインの視点は RenderSystem::SetMaterialDebugView の値を使い、ここは読まない）
        MaterialDebugView m_materialDebugView = MaterialDebugView::None;
    };

    /// @brief 点光源かスポット 1 つの、描画の値（LightComponent::BuildPunctualLightData が作る）。
    /// @note  減衰は、範囲の窓 saturate(1 − (d / 範囲)⁴)² ÷ (d² + 1) × スポットの角度の減衰（PunctualLightMath.hlsli）。点光源は、角度の減衰が
    ///        いつも 1 になる cos の値（外側 −2、内側 −1）を持つ。
    struct PunctualLightData {
        Vector3 m_position;                         ///< ワールドの位置
        Vector3 m_direction = { 0.0f, 0.0f, 1.0f }; ///< 光の進む向き（スポットだけが使う。正規化しなくてよい）
        Vector3 m_color;                            ///< 色 × 強さ
        float m_range = 10.0f;                      ///< 届く範囲（m。0 より大きい）
        float m_spotCosOuter = -2.0f;               ///< cos(外側の半角)。点光源は −2
        float m_spotCosInner = -1.0f;               ///< cos(内側の半角)。点光源は −1
        bool m_isDistanceFadeEnabled = true;        ///< カメラから遠い（範囲の 100 倍より先の）とき、薄めて外すか（LightComponent::SetDistanceFadeEnabled。9e5a）
        bool m_castsShadows = false;                ///< 影を落とすか（LightComponent::SetPunctualShadowEnabled。影の絵の枠をもらえた光だけ。9e5b）
        std::uint32_t m_cookieTextureIndex = 0xFFFFFFFFu; ///< 光の模様のテクスチャの SRV の枡の番号（スポットだけ。無ければ 0xFFFFFFFF。テクスチャは LightComponent が持つ。9e5b の b④）
    };

    /// @brief ライトの情報。平行光源 1 つと環境光（影は平行光源だけ）。点光源とスポットは、RenderFrame::m_punctualLights にある（9e5a）。
    struct LightData {
        /// 光が進む向き（正規化しなくてよい）
        Vector3 m_direction = { 0.5f, -1.0f, 0.3f };
        Vector4 m_color = { 1.0f, 1.0f, 1.0f, 1.0f };                               ///< シェーダーの値（ToShaderColor(色) × 強さ。LightComponent が作る。9e1）
        Vector4 m_ambientColor = ToShaderColor(Vector4{ 0.2f, 0.2f, 0.25f, 1.0f }); ///< シェーダーの値（ライトの無い場面の既定は、見た目の色 (0.2, 0.2, 0.25)。9e1）
        /// 環境光への上乗せ（シェーダーの値。雷の明るさ。天気の見た目の w4）。m_ambientColor には足してある。空から作る環境の光が on のフレームは、環境光の色を読まないので、
        /// シェーダーが環境の拡散にこの値を足す（雷の無いフレームは 0）
        Vector4 m_ambientBoost = { 0.0f, 0.0f, 0.0f, 0.0f };
        /// 影（LightComponent の影の設定。ライトの無い場面は影を落とさない）
        bool m_shouldCastShadows = false;
        float m_shadowDistance = 20.0f;                                 ///< カメラからこの深さまで影を付ける（m）
        /// レイの影のフレームで、草木の影（影の絵）を付ける深さ（m。0 なら m_shadowDistance と同じ。それより遠い値は m_shadowDistance で切る。影の絵のフレームでは使わない。T1）
        float m_vegetationShadowDistance = 0.0f;
        float m_shadowStrength = 1.0f;                                  ///< 0〜1。影の所の光を 1 − 強さ まで下げる
        std::uint32_t m_shadowCascadeCount = 4;                         ///< 段の数（1〜kMaxShadowCascades）
        float m_shadowDepthBias = 1.0f;                                 ///< 比べる深度のずらし（テクセルの大きさを単位にする）
        float m_shadowNormalBias = 1.0f;                                ///< 受ける位置を法線の向きにずらす量（テクセルの大きさを単位にする）
        bool m_shouldShowShadowCascades = false;                        ///< 段ごとに色を付ける（Debug の確かめ用。LightComponent のインスペクターの欄）
        ShadowTechnique m_shadowTechnique = ShadowTechnique::ShadowMap; ///< 影の付け方（7c）
    };

    /// @brief 影の段（カスケード）の、このフレームの値。RenderSystem::Draw が光と視点ごとのカメラから作り（FitShadowCascades。ShadowCascadeFitting.h。RenderViewFrame::m_shadowCascades。8c-2）、
    ///        ShadowPass が描くのに使う。m_count が 0 なら影なし。
    struct ShadowCascades {
        static constexpr std::uint32_t kMaxCount = 4; ///< ShaderConstants.h の kMaxShadowCascades と同じ（RenderFrame.h は ShaderConstants.h を include しないので、ここにも書く。ShadowCascadeFitting.cpp の static_assert で合わせる）

        std::uint32_t m_count = 0;
        std::array<Matrix, kMaxCount> m_viewProjections; ///< 段ごとの、ワールド → 光のクリップ空間（正射影。xy は段の枠の -1〜1（y は上が +）、深度は 0〜1）
        std::array<float, kMaxCount> m_splitDepths{};    ///< 段ごとの、受け持つビューの深さの終わり（最後の段は影の距離。カメラの遠い面の方が近ければ、そこ）
        std::array<float, kMaxCount> m_texelSizes{};     ///< 段ごとの、影の絵の 1 テクセルのワールドの大きさ（m）
        std::array<float, kMaxCount> m_depthBiases{};    ///< 段ごとの、比べる深度から引くずらし（光のクリップ空間の深度の単位）
    };

    /// @brief 点光源とスポットの影の枠（RenderSystem が視点ごとに、影を落とす光に配った物。PunctualShadowPass が枠ごとに描く。9e5b）。
    struct PunctualShadows {
        static constexpr std::uint32_t kMaxCount = 16; ///< ShaderConstants.h の kMaxPunctualShadowTiles と同じ（PunctualShadowAllocation.cpp の static_assert で合わせる）

        std::uint32_t m_count = 0;                       ///< 使う枠の数（0 なら、この視点に影を落とす点の光は無い）
        std::array<Matrix, kMaxCount> m_viewProjections; ///< 枠ごとの、ワールド → 光のクリップ空間（透視投影。xy は枠の -1〜1（y は上が +）、深度は 0〜1）
    };

    /// @brief 視点の番号（8c-2）。出力の大きさに合わせる的を持つパスが、的を視点ごとに持ち分けるのに使う（IRenderPass::OnResize と RenderViewFrame::m_id）。
    enum class RenderViewId : std::uint8_t {
        Main,   ///< メインの視点（RenderFrame::m_mainView。Release の画面と、Debug の Game の窓）
        Editor, ///< 編集用の視点（RenderFrame::m_editorView。Debug の Scene の窓。8c-2。Release では使わない）
        Count,
    };

    /// @brief 視点の番号の、ログに出す名前（"main" か "editor"。視点ごとの的を作れなかった Warn に使う）。
    [[nodiscard]] constexpr const char* GetRenderViewName(RenderViewId view) { return view == RenderViewId::Editor ? "editor" : "main"; }

    /// @brief 視点 1 つ分の、このフレームの値。RenderSystem::Draw が視点ごとに作り、パスは RenderContext（m_viewFrame と GetView）から読む（8c-2）。
    /// @note  パスは、視点で変わる値（view、projection、カメラの位置、ポストエフェクトと空の設定、影の段）を、RenderFrame::m_mainView から直に読まない
    ///        （2 つ目の視点が、メインの視点の値で、文も出ずに描かれるため）。
    struct RenderViewFrame {
        RenderViewId m_id = RenderViewId::Main;  ///< 視点の番号
        const RenderView* m_view = nullptr;      ///< この視点の描画のパラメーター（借用。Draw の間だけ有効。RenderSystem::Draw が必ず入れる）
        /// この視点の影の段（RenderSystem::Draw が、光とこの視点から作る。m_count が 0 なら影なし）。レイの影のフレームでは、草木の影の絵の段
        /// （m_isVegetationShadowMapActive が true の時だけ ShadowPass が描く。草木の影の距離で作る。T1 の形 M）
        ShadowCascades m_shadowCascades;
        float m_rayTracedShadowDistance = 0.0f;    ///< レイの影のフレームの、影線を飛ばす深さ（光の影の距離をカメラの遠い面で切った値。FrameCB の g_shadowDistance。T1）
        /// レイの影のフレームで、影を落とす草木だけを影の絵に描き、レイの影に重ねるか（RenderSystem::Draw が決める。影の描き手のどれかに描く物があり、ShadowPass がある時。T1 の形 M）
        bool m_isVegetationShadowMapActive = false;
        bool m_isAmbientOcclusionActive = false; ///< この視点に遮蔽（AO）を描くか（RenderSystem::Draw が決め、場面の TLAS を作れなければ下ろす。true なら AmbientOcclusionPass が描く。7c-2）
        MaterialDebugView m_materialDebugView = MaterialDebugView::None; ///< この視点の、材質の値を色で見る表示（RenderSystem::Draw が決める。FrameCB の g_materialDebugView）
        bool m_isPathTraced = false;             ///< この視点をパストレースで描くか（Debug の「表示」の描き方。RenderSystem::SetPathTracedView の視点だけ true。Release はいつも false。PT0）
        bool m_shouldCapturePathTrace = false;   ///< このフレームの撮る頼み（F9）で、パストレースの蓄積も読み戻すか（メインの視点がパストレースのときだけ。PT0）
        bool m_shouldDrawDebugLines = true;      ///< この視点にデバッグの線を描くか（DebugLinePass が見る。Debug の Game の窓の上の帯の「デバッグの線」を外すと、メインの視点だけ false。8c-2）
        /// この視点の視錐台で見える物の印（物の表の番号ごとに 1 が見える。RenderSystem::Draw が物の表の後に作る。IsObjectVisible で読む。DOD-2a の ①）。
        /// 空なら、どの物も見える（カリングを切ったときと、物の表を書けなかったフレーム）。借用（Draw の間だけ有効）
        std::span<const std::uint8_t> m_visibleObjects;
        /// 影の段ごとの、段の箱（近い面は見ない）に入る物の印（形は m_visibleObjects と同じ。ShadowPass が段ごとに見る。空なら、その段にどの物も描く）
        std::array<std::span<const std::uint8_t>, ShadowCascades::kMaxCount> m_shadowCasterObjects;
        PunctualShadows m_punctualShadows; ///< この視点の、点光源とスポットの影の枠（RenderSystem::Draw が、光とこの視点から配る。m_count が 0 なら無い。9e5b）
        /// 点の光の影の枠ごとの、枠の視錐台（近い面は見ない）に入る物の印（形は m_visibleObjects と同じ。PunctualShadowPass が見る。空なら全部描く。9e5b）
        std::array<std::span<const std::uint8_t>, PunctualShadows::kMaxCount> m_punctualShadowCasterObjects;
#if ENGINE_DEBUG_TOOLS
        /// メッシュシェーダーの道の塊の数え札と止めた視点（借用。RenderSystem がメインの視点だけに置く。描く側が MeshletCullDebug::Scope で使う。DOD-2 の ⑫b）
        MeshletCullDebug* m_meshletCullDebug = nullptr;
#endif
    };

    /// @brief 霧の箱 1 つ（Scene::CollectRender が、動いている FogVolumeComponent から作る。天気の見た目の w3）。
    struct FogVolumeData final {
        Matrix m_worldToUnitBox;      ///< ワールド → 箱の単位の立方体（中心 0、各軸 -0.5〜0.5）の行列（行ベクトルに右から掛ける）
        Vector3 m_center;             ///< 箱の中心（ワールド。カメラに近い箱を選ぶのに使う）
        float m_density = 0.0f;       ///< 濃さ（箱の底での、1 m あたりの消える割合）
        float m_edgeSoftness = 0.0f;  ///< 縁のやわらかさ（0〜1。箱の半分の大きさに比べた、縁で薄くなる幅）
        float m_heightFalloff = 0.0f; ///< 上への落ち方（1/m。箱の底から 1 m 上がるごとに exp(-落ち方) 倍）
        float m_bottomHeight = 0.0f;  ///< 箱の底の高さ（ワールドの y。上への落ち方の基準）
    };

    /// @brief このフレームの霧（Scene::CollectRender が、Scene の天気の値と霧の箱から作る。天気の見た目の w3）。
    struct FogSettings final {
        float m_density = 0.0f;                ///< 高さの霧の濃さ（基準の高さでの 1 m あたりの消える割合。0 なら高さの霧は無い）
        float m_baseHeight = 0.0f;             ///< 高さの霧の基準の高さ（ワールドの y）
        float m_heightFalloff = 0.2f;          ///< 高さの霧の上への落ち方（1/m）
        float m_maxDistance = 1000.0f;         ///< 空の画素（深度 1）に掛ける霧の距離（m）
        Vector3 m_tint = { 1.0f, 1.0f, 1.0f }; ///< 霧の色の掛け値（見た目の色。RenderSystem が ToShaderColor で直す。FW12-COL-001）
        std::vector<FogVolumeData> m_volumes;  ///< 動いている霧の箱（登録の順。RenderSystem が視点ごとに近い kMaxFogVolumes 個を選ぶ）

        /// @brief 霧を掛けるか（高さの霧か、霧の箱がある）。
        [[nodiscard]] bool IsActive() const { return m_density > 0.0f || !m_volumes.empty(); }
    };

    /// @brief 稲妻の帯の折れ線の点の数の上限（LightningPass と LightningVS.hlsl の LIGHTNING_MAX_POINTS と同じ。天気の見た目の w4）。
    inline constexpr std::size_t kLightningMaxPoints = 12;

    /// @brief このフレームの稲妻の帯（天気の見た目の w4。Scene::CollectRender が WeatherSystem の雷から作り、LightningPass が描く）。
    struct LightningBoltData final {
        std::array<Vector3, kLightningMaxPoints> m_points{}; ///< 折れ線の点（ワールド。点 0 が雲）
        std::uint32_t m_pointCount = 0;                      ///< 使う点の数（2 未満なら描かない）
        float m_width = 0.0f;                                ///< 帯の幅（m）
        Vector3 m_color;                                     ///< 光る色（シェーダーの値。露出の前の HDR）
    };

    /// @brief 天気の粒の降る場所 1 つ（上から見た円。天気の見た目の w2。Scene::CollectRender が WeatherSystem の降る場所から作る）。
    struct WeatherParticleArea final {
        float m_centerX = 0.0f;   ///< 円の中心（ワールドの x）
        float m_centerZ = 0.0f;   ///< 円の中心（ワールドの z）
        float m_radius = 0.0f;    ///< 半径（m）
        float m_edgeWidth = 0.0f; ///< 縁で弱まる幅（m）
        float m_intensity = 0.0f; ///< この場所の強さ（0〜1。全体の強さに掛ける）
        bool m_isSnow = false;    ///< 雪の場所か（false なら雨）
        float m_ceilingHeight = std::numeric_limits<float>::max(); ///< 降り始める高さの上限（ワールドの y。WeatherArea::m_ceilingHeight。既定は上限なし）
    };

    /// @brief 火の粉の出どころ 1 つ（燃える火の光のまとまり。天気の見た目の w5。FireLightComponent::AppendRenderData が作る）。
    struct FireEmberSource final {
        Vector3 m_center;      ///< まとまりの重心（ワールド）
        float m_spread = 0.0f; ///< 生む点を散らす半径（m）
        float m_rate = 0.0f;   ///< 1 秒あたりの候補の数
    };

    /// @brief 水しぶきの出どころの、線への最短の距離（m。線は center ± halfLine。halfLine が 0 なら center までの距離）。
    ///        出す距離と近い順は、この距離で比べる（奥行きの分は数えない。R の水しぶきの r1）。
    [[nodiscard]] inline float ComputeWaterSprayLineDistance(const Vector3& center, const Vector3& halfLine, const Vector3& point) {
        const Vector3 offset = point - center;
        const float lengthSquared = halfLine.LengthSquared();
        if (!(lengthSquared > 0.0f)) {
            return offset.Length();
        }
        const float along = std::clamp(offset.Dot(halfLine) / lengthSquared, -1.0f, 1.0f);
        return (offset - halfLine * along).Length();
    }

    /// @brief 水しぶきの出どころ 1 つ（R の水しぶき。WaterSprayComponent::AppendRenderData が作り、WeatherParticlePass が生む）。
    struct WaterSpraySourceData final {
        Vector3 m_position;                ///< 出す所（ワールド。線と奥行きがあれば、その真ん中）
        Vector3 m_velocity;                ///< しずくを飛ばす向きと速さ（m/秒）
        float m_spreadCos = 1.0f;          ///< 飛ばす向きの広がり（円錐の半分の角の cos）
        std::array<float, 4> m_rates = {}; ///< 層ごとの毎秒の数（しずく、密なしぶき、泡の輪、霧。強さと全体の量を掛けた後）
        Vector3 m_halfLine;                ///< 線の半分（m。出す所は m_position ± m_halfLine の線の上。0 なら線なし。r1）
        Vector3 m_halfDepth;               ///< 奥行きの半分（m。線から ± m_halfDepth の帯に広げる。0 なら奥行きなし。r1）
        float m_maxDistance = 0.0f;        ///< その Component の出す距離（m。線か奥行きのある出どころを、境目の手前で薄くするのに使う。r1）
        float m_cloudSizeScale = 1.0f;     ///< 密なしぶきの板の大きさの倍率（WaterSpraySource::m_cloudSizeScale を範囲に収めた物）

        /// @brief 層の毎秒の数の和。
        [[nodiscard]] float GetTotalRate() const { return m_rates[0] + m_rates[1] + m_rates[2] + m_rates[3]; }

        /// @brief 線か奥行きがあるか（どちらも 0 なら、今までの点の出し方）。
        [[nodiscard]] bool HasExtent() const { return m_halfLine.LengthSquared() > 0.0f || m_halfDepth.LengthSquared() > 0.0f; }
    };

    /// @brief このフレームの天気の粒（雨と雪。天気の見た目の w2。Scene::CollectRender が Scene の天気の値から作り、WeatherParticlePass が読む）。
    struct WeatherParticleSettings final {
        float m_rainIntensity = 0.0f;                     ///< 雨の強さ（0〜1）
        float m_snowIntensity = 0.0f;                     ///< 雪の強さ（0〜1）
        Vector3 m_wind = { 0.0f, 0.0f, 0.0f };            ///< 風（xz の向き × 強さ。m/秒）
        std::vector<WeatherParticleArea> m_areas;         ///< 降る場所（その降り物の場所が無ければ、どこにでも降る。Scene は clear してから詰める）
        std::vector<FireEmberSource> m_emberSources;      ///< 火の粉の出どころ（燃える火の光。w5。Scene は clear してから詰める）
        std::vector<WaterSpraySourceData> m_spraySources; ///< 水しぶきの出どころ（R の水しぶき。Scene は clear してから詰める）

        /// @brief 雨か雪が降っているか、火の粉の出どころがあるか。
        [[nodiscard]] bool IsActive() const { return m_rainIntensity > 0.0f || m_snowIntensity > 0.0f || !m_emberSources.empty() || !m_spraySources.empty(); }
    };

    /// @brief 1 フレーム分の描画の入力。Scene が埋め、RenderSystem::Draw が使う。
    /// @note  視点ごとに決まる値（影の段、AO を描くか）は RenderViewFrame にある（8c-2 の前は、ここに 1 つずつあった）。
    ///        描画の要求（m_queue）と光（m_light と m_punctualLights）は、どの視点にも同じ物を使う（要求は、カメラで切り捨てていない。視点で変わるのは、
    ///        透明の物と粒の並べ替えと、点光源とスポットの絞り込み（その視点に届く光だけを使う。9e5a）で、RenderSystem::Draw が視点ごとに行う）。
    struct RenderFrame {
        RenderQueue m_queue;
        RenderView m_mainView;
        LightData m_light;
        /// 場面の点光源とスポット（Scene::CollectRender が、動いている物を全部、登録の順に詰める。数の上限は無い。既定は 0 個。9e5a）。
        /// RenderSystem::Draw が、視点ごとに絞って（PunctualLightCulling.h）、光の記録にして GPU へ渡す。フレームをまたいで確保した分を使い回す
        /// （Scene は clear してから詰める）
        std::vector<PunctualLightData> m_punctualLights;
        /// 天気の粒（雨と雪。既定は降らない。天気の見た目の w2）
        WeatherParticleSettings m_weatherParticles;
        /// 稲妻の帯（点の数が 0 のフレームは描かない。天気の見た目の w4）
        LightningBoltData m_lightning;
        FogSettings m_fog;                      ///< 霧（高さの霧と霧の箱。既定は無し。Scene は霧の箱の列を clear してから詰める。天気の見た目の w3）
        bool m_isRayTracedShadowActive = false; ///< このフレームの影をレイで付けるか（RenderSystem::Draw が頭で決める。Scene は埋めない。光と GPU で決まり、視点に依らない。
                                                ///< true なら ShadowPass は物の要求を描かない（草木の影の絵を重ねる視点だけ、草木を描く。7c・T1）
#if ENGINE_DEBUG_TOOLS
        /// 編集用の視点（Debug の Scene の窓。8c-2）。入っているフレームだけ、RenderSystem::Draw が、メインの視点と同じ要求と光を、この視点で編集用の的
        /// （RenderSystem::ResizeEditorOutput）にもう一度描く。Scene は埋めない（Application が毎フレーム、Scene の窓が絵を出したフレームは入れ、出さなかったフレームは空にする）
        std::optional<RenderView> m_editorView;
        /// メインの視点を描かないか（Debug の Game の窓の絵が見えないフレーム。Application が毎フレーム決める。true の間、RenderSystem::Draw は影の束と場面の束を開かず、
        /// 後の束でもメインの視点のパスを描かない。撮る頼み（RequestCapture）のあるフレームは、Game の窓の絵を撮るので描く。8c-2）
        bool m_isMainViewHidden = false;
        /// メインの視点にデバッグの線を描かないか（Debug の Game の窓の上の帯の「デバッグの線」を外したとき。編集用の視点には描く。8c-2）
        bool m_isMainViewDebugLinesHidden = false;
        /// LOD の段を選ぶ視点を止めるか（Debug のプロファイラーの窓の「LOD の視点を止める」。Application が CollectRender の前に入れ、Scene が前の視点を使い続ける。DOD-2 の ⑫b）
        bool m_isLodViewFrozen = false;
        /// 編集用の視点にデバッグの線を描かないか（Debug の Scene の窓の下の帯の「デバッグの線」を外したとき。メインの視点には描く。8c-2c）
        bool m_isEditorViewDebugLinesHidden = false;
        /// 編集用の視点にだけ描く線（Debug の Scene の窓の格子。8c-2c）。EditorLinePass が、場面の的に深度を見て描く（手前の不透明の物に隠れ、ポストエフェクトも掛かる。透明の物と粒には隠れない）。
        /// Scene は埋めない（Application が毎フレーム、Scene の窓の値（SceneViewPanel::BuildEditorLines）で入れ直す。格子を出さないフレームは空）
        std::vector<DebugLine> m_editorLines;
#endif
    };
} // namespace Engine
