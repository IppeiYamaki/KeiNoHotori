#include "Engine/Render/SkyPass.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Render/AtmosphereParameters.h"
#include "Engine/Render/AtmosphereTables.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 全画面の三角形の頂点の数（SkyVS が SV_VertexID 0〜2 から作る）。
        constexpr UINT kSkyVertexCount = 3;

        /// @brief 太陽の円に掛ける Mie の散乱の定数 × 太陽の明るさ（古い空の式の値のまま。9e2w の a⑥ で古い式を消した後も、太陽の円の明るさを変えない）。
        constexpr float kSunDiskMieScatter = 0.0010f * 20.0f;
        /// @brief 太陽の円の明るさの係数（High Quality の形）と、光の色を割る強さの範囲（暗い光でも太陽が明るく見え、明るい光で強くなりすぎない）。
        constexpr float kSunDiskIntensityFactor = 15.0f;
        constexpr float kMinLightColorIntensity = 0.25f;
        constexpr float kMaxLightColorIntensity = 1.0f;
        /// @brief Mie の位相の分母の指数（太陽の大きさのこの乗 × 係数）。
        constexpr float kSunSizePhasePower = 0.65f;
        constexpr float kSunSizePhaseScale = 10.0f;

        /// @brief 空の値（SkyCB）を作る（視点の逆行列と、視点によらない欄。視点によらない欄は MakeSkyEnvironmentConstants が作る）。
        /// @return ビューの回転と投影の逆行列が作れれば true（作れないカメラでは空を描かない）
        [[nodiscard]] bool TryMakeSkyConstants(const RenderView& view, const LightData& light, SkyCB& outConstants) {
            Matrix inverseViewProjection;
            if (!TryMakeSkyInverseViewProjection(view, inverseViewProjection)) {
                return false;
            }
            SkyCB constants;
            constants.g_skyInverseViewProjection = inverseViewProjection;
            MakeSkyEnvironmentConstants(view.m_sky, light, constants);
            outConstants = constants;
            return true;
        }
    } // namespace

    bool TryMakeSkyInverseViewProjection(const RenderView& view, Matrix& outInverse) {
        // ビュー行列の平行移動（4 行目）を 0 にして回転だけにし、投影と合わせた行列の逆で、遠い面の点をワールドの向きへ戻す
        Matrix viewRotation = view.m_view;
        viewRotation.Set(3, 0, 0.0f);
        viewRotation.Set(3, 1, 0.0f);
        viewRotation.Set(3, 2, 0.0f);
        bool isInvertible = false;
        const Matrix inverse = (viewRotation * view.m_projection).Inverse(&isInvertible);
        if (!isInvertible) {
            return false;
        }
        outInverse = inverse;
        return true;
    }

    void MakeSkyEnvironmentConstants(const SkySettings& sky, const LightData& light, SkyCB& outConstants) {
        // 太陽へ向かう向きは、光が進む向きの逆（光の向きが 0 なら 0 のまま。空の式は 0 の向きでも NaN にならない）
        outConstants.g_skySunDirection = -light.m_direction.Normalized();
        outConstants.g_skyExposure = sky.m_exposure;
        // 大気の厚さ、色味、地面の色は、大気の表（AtmosphereTables。AtmosphereParameters.h の MakeAtmosphereParameters）に効く（9e2w の a⑥ で古い空の式の欄を消した）
        outConstants.g_skyKmESun = kSunDiskMieScatter;
        outConstants.g_skySunPhaseExponent = std::pow(sky.m_sunSize, kSunSizePhasePower) * kSunSizePhaseScale;
        // 太陽の色の係数は、光の色（負の成分は 0 にする）を、RGB の長さを範囲に収めた値で割る
        const Vector3 lightColor(std::max(light.m_color.x, 0.0f), std::max(light.m_color.y, 0.0f), std::max(light.m_color.z, 0.0f));
        const float lightColorIntensity = std::clamp(lightColor.Length(), kMinLightColorIntensity, kMaxLightColorIntensity);
        outConstants.g_skySunColor = lightColor * (kSunDiskIntensityFactor / lightColorIntensity);
        outConstants.g_skySunConvergence = sky.m_sunSizeConvergence;
    }

    bool IsSameSkyEnvironment(const SkyCB& a, const SkyCB& b) {
        // 環境の光に効く欄（Sky.hlsli の 1 引数の EvaluateSkyRadiance が読む物）を、欄ごとにビットで比べる（−0 と 0、NaN の違いも違いとして作り直す）。
        // 太陽の向き、露出、表を読める印と表の版（表の中身が変わると版が増える。大気の厚さ、色味、地面の色、散乱の倍率、半径の変化も版に入る。
        // 枡の番号は作った後は変わらないので比べない）、月の散乱の向きと倍率を比べる。逆行列と、太陽の円にだけ効く 4 つ（g_skyKmESun、g_skySunPhaseExponent、
        // g_skySunColor、g_skySunConvergence。AddSkySunDisk が読む）、月の円盤と光の輪、星、暗い所の下限は、環境の光に入れないので比べない
        // 雲の層（9e2w の b④）は、模様の絵の番号、量、高さ、大きさ、厚さを比べ、ずれ（風とカメラの位置）は比べない（問 b-1 の A。流れても作り直さない）
        // 体積の雲の欄は体積の雲の版（SkyVolumetricPS）だけが読み、環境の光に入れないので、比べない
        static_assert(sizeof(SkyCB) == 224, "SkyCB に欄を足したら、Sky.hlsli の 1 引数の EvaluateSkyRadiance が読む欄かを見て、読むなら IsSameSkyEnvironment の比べに足す");
        const auto isSameBits = [](const auto& left, const auto& right) { return std::memcmp(&left, &right, sizeof(left)) == 0; };
        return isSameBits(a.g_skySunDirection, b.g_skySunDirection) && isSameBits(a.g_skyExposure, b.g_skyExposure) &&
            isSameBits(a.g_skyAtmosphereEnabled, b.g_skyAtmosphereEnabled) && isSameBits(a.g_skyAtmosphereRevision, b.g_skyAtmosphereRevision) &&
            isSameBits(a.g_skyMoonDirection, b.g_skyMoonDirection) && isSameBits(a.g_skyMoonScatter, b.g_skyMoonScatter) &&
            isSameBits(a.g_skyCloudNoiseIndex, b.g_skyCloudNoiseIndex) && isSameBits(a.g_skyCloudCoverage, b.g_skyCloudCoverage) &&
            isSameBits(a.g_skyCloudHeight, b.g_skyCloudHeight) && isSameBits(a.g_skyCloudInvScale, b.g_skyCloudInvScale) &&
            isSameBits(a.g_skyCloudThickness, b.g_skyCloudThickness);
    }

    void ApplySkyCloudCameraOffset(const RenderView& view, SkyCB& constants) {
        if (constants.g_skyCloudCoverage <= 0.0f) {
            return;
        }
        // 模様の幅で巻き戻して、float の桁を保つ
        const float scale = view.m_sky.m_cloudScale;
        constants.g_skyCloudOffsetX = std::fmod(constants.g_skyCloudOffsetX + view.m_position.x * kAtmosphereWorldUnitToKm, scale);
        constants.g_skyCloudOffsetZ = std::fmod(constants.g_skyCloudOffsetZ + view.m_position.z * kAtmosphereWorldUnitToKm, scale);
    }

    void ApplyVolumetricCloudConstants(const RenderView& view, bool isAllowed, SkyCB& constants) {
        const SkySettings& sky = view.m_sky;
        if (!isAllowed || !sky.m_areVolumetricCloudsEnabled || constants.g_skyCloudCoverage <= 0.0f) {
            return; // 欄は 0 のままで、SkyPass は体積の雲なしの SkyPS（2D の層）で描く
        }
        constants.g_skyVolumetricCloudsEnabled = sky.m_isStormCloudEnabled ? 2u : 1u;
        constants.g_skyCloudLayerDepth = sky.m_cloudLayerDepth;
        // 巻き戻す幅が大きいので、カメラの位置から引いて巻き戻す所まで double で計算し、最後に 1 回だけ float にする
        const double period = static_cast<double>(sky.m_cloudScale) * SkySettings::kVolumetricCloudPeriod;
        constants.g_skyVolumetricCloudOffsetX =
            static_cast<float>(std::fmod(static_cast<double>(view.m_position.x) * kAtmosphereWorldUnitToKm - sky.m_volumetricCloudOffsetX, period));
        constants.g_skyVolumetricCloudOffsetZ =
            static_cast<float>(std::fmod(static_cast<double>(view.m_position.z) * kAtmosphereWorldUnitToKm - sky.m_volumetricCloudOffsetZ, period));
    }

    SkyPass::~SkyPass() { Finalize(); }

    bool SkyPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_pipelineStates != nullptr) {
            return true;
        }
        // シェーダーと PSO の表は、RenderSystem が持つ物を借りる（RenderSystem はパスを終えてから手放す）。PSO は RenderSystem の起動時の表で作ってある
        m_shader = renderSystem.GetStandardShader(StandardShader::Sky);
        if (m_shader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard sky shader is not loaded.");
            Finalize();
            return false;
        }
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_atmosphereTables = &renderSystem.GetAtmosphereTables();
        m_isVolumetricCloudAllowed = !device.IsUnifiedMemoryArchitecture();
        if (m_isVolumetricCloudAllowed) {
            // 体積の雲の版（9e2w の d6）。無ければ体積の雲を使わない（欄を 0 のままにして 2D の層で描く）
            m_volumetricShader = renderSystem.GetStandardShader(StandardShader::SkyVolumetric);
            if (m_volumetricShader == nullptr) {
                ENGINE_LOG_WARN("The volumetric sky shader is not loaded. The volumetric clouds are drawn as the 2D layer.");
                m_isVolumetricCloudAllowed = false;
            }
        }
        return true;
    }

    void SkyPass::PrepareFrame(const RenderFrame& frame) {
        const SkySettings& sky = frame.m_mainView.m_sky;
        if (m_isVolumetricCloudAllowed || m_hasNotifiedVolumetricFallback || !sky.m_isEnabled || !sky.m_areVolumetricCloudsEnabled || sky.m_cloudCoverage <= 0.0f) {
            return;
        }
        m_hasNotifiedVolumetricFallback = true;
        ENGINE_LOG_INFO("The volumetric clouds are drawn as the 2D layer on an integrated GPU.");
    }

    void SkyPass::Finalize() {
        m_pipelineStates = nullptr;
        m_atmosphereTables = nullptr;
        m_volumetricShader.reset();
        m_shader.reset();
    }

    void SkyPass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_shader != nullptr, "SkyPass is not initialized.");
        const RenderView& view = context.GetView();
        if (!view.m_sky.m_isEnabled) {
            return;
        }
        SkyCB constants;
        if (!TryMakeSkyConstants(view, context.m_frame.m_light, constants)) {
            return;
        }
        // 表があれば表の番号を書く（表がまだ無いフレームは欄が 0 のままで、空は黒。9e2w の a③・a⑥）
        m_atmosphereTables->ApplyToSkyConstants(view.m_sky, context.m_frame.m_light, constants);
        ApplySkyCloudCameraOffset(view, constants);
        ApplyVolumetricCloudConstants(view, m_isVolumetricCloudAllowed, constants);
        // PSO を先に取る（作れない鍵のフレームは、リングを使わずに戻る。シェーダーの読み直しで版が進んだら、ここで新しい版の鍵を引く）。
        // 体積の雲の欄が 0 でないフレームだけ、体積の雲の版を使う（9e2w の d6。行進を同じシェーダーに入れると、雲なしの空まで重くなるため）
        Shader& shader = constants.g_skyVolumetricCloudsEnabled != 0 && m_volumetricShader != nullptr ? *m_volumetricShader : *m_shader;
        PipelineStateKey key{};
        key.m_shader = &shader;
        key.m_shaderVersion = shader.GetVersion();
        key.m_rasterizer = RasterizerStateType::CullBack;     // 全画面の三角形は画面の上で時計回り（表）
        key.m_depthStencil = DepthStencilStateType::ReadOnly; // z = w の遠い面を LESS_EQUAL で比べ、深度が消したときの 1 のままの画素だけに描く（書かない）
        key.m_blend = BlendStateType::Opaque;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
        if (pipelineState == nullptr) {
            return; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）
        }
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        if (!m_constants.WriteAndBind(context.m_device.GetUploadRing(), commandList, kRootParameterSkyCB, constants)) {
            return; // リングが溢れた（Error は UploadRing が出す）。空を描かない
        }
        commandList->SetPipelineState(pipelineState);
        // 三角形の列は PSO に入らないコマンドリストの状態なので、前のパスに頼らずに置く（頂点バッファは置かない。SkyVS は SV_VertexID だけを読む）
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        commandList->DrawInstanced(kSkyVertexCount, 1, 0, 0);
        // 戻す物は無い（ラスタライザー、ブレンド、深度は PSO の中にあり、後のパスは自分の PSO を置く）
    }
} // namespace Engine
