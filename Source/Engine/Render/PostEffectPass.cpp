#include "Engine/Render/PostEffectPass.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <string>

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GpuMarkerScope.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Platform/Time.h"
#include "Engine/Render/AutoExposure.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/SceneTargetPass.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 全画面の三角形の頂点の数（FullScreenVS が SV_VertexID 0〜2 から作る）。
        constexpr UINT kFullScreenVertexCount = 3;

        /// @brief 段の 1 辺の画素の数（1 つ大きい物の半分。切り上げで、最小 1）。
        [[nodiscard]] std::uint32_t HalveLevelSize(std::uint32_t size) { return std::max(1u, (size + 1) / 2); }

        /// @brief 枡の番号を、テクスチャの番号のルート定数の textureSlot の位置に置く。
        void SetTexture(ID3D12GraphicsCommandList* commandList, std::uint32_t textureSlot, std::uint32_t srvIndex) {
            commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, srvIndex, textureSlot);
        }

        /// @brief 自動の露出の計算の資源の番号（b12）の並び（AutoExposure.hlsli の AUTO_EXPOSURE_*_SLOT と同じ。9e5c）。
        constexpr std::uint32_t kAutoExposureSourceSlot = 0;
        constexpr std::uint32_t kAutoExposureCellsSlot = 1;
        constexpr std::uint32_t kAutoExposureValuesSlot = 2;
        constexpr std::uint32_t kAutoExposureIndexCount = 3;
        static_assert(kAutoExposureIndexCount <= kComputeIndexCount, "the auto exposure shaders use more resource indices than the compute root signature has.");

        /// @brief 自動の露出の 2 つのバッファを作る（初めの倍率は 1。9e5c）。
        [[nodiscard]] bool CreateAutoExposureBuffers(GraphicsDevice& device, RenderViewId view, std::unique_ptr<GpuBuffer>& cells, std::unique_ptr<GpuBuffer>& values) {
            const bool isEditor = view == RenderViewId::Editor;
            GpuBufferDesc cellsDesc;
            cellsDesc.m_elementSize = sizeof(float);
            cellsDesc.m_elementCount = kAutoExposureCellCount;
            cellsDesc.m_isUnorderedAccess = true;
            cellsDesc.m_name = isEditor ? L"AutoExposureCellsEditor" : L"AutoExposureCells";
            cells = GpuBuffer::Create(device, cellsDesc);
            GpuBufferDesc valuesDesc;
            valuesDesc.m_elementSize = sizeof(float);
            valuesDesc.m_elementCount = kAutoExposureValueCount;
            valuesDesc.m_isUnorderedAccess = true;
            valuesDesc.m_name = isEditor ? L"AutoExposureValuesEditor" : L"AutoExposureValues";
            const std::array<float, kAutoExposureValueCount> initialValues = { 1.0f, 0.0f, 0.0f, 0.0f };
            values = GpuBuffer::Create(device, valuesDesc, std::as_bytes(std::span<const float>(initialValues)));
            return cells != nullptr && values != nullptr; // Error は GpuBuffer::Create が出す
        }
    } // namespace

    PostEffectPass::PostEffectPass(SceneTargetPass& sceneTargetPass) : m_sceneTargetPass(&sceneTargetPass) {}

    PostEffectPass::~PostEffectPass() { Finalize(); }

    bool PostEffectPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        // シェーダー、PSO の表、白は、RenderSystem が持つものを借りる（RenderSystem はパスを終えてから手放す）
        m_prefilterShader = renderSystem.GetStandardShader(StandardShader::BloomPrefilter);
        m_downsampleShader = renderSystem.GetStandardShader(StandardShader::BloomDownsample);
        m_upsampleShader = renderSystem.GetStandardShader(StandardShader::BloomUpsample);
        m_compositeShader = renderSystem.GetStandardShader(StandardShader::PostEffectComposite);
        m_fxaaShader = renderSystem.GetStandardShader(StandardShader::Fxaa);
        m_autoExposureCellsShader = renderSystem.LoadEngineComputeShader("AutoExposureCellsCS");
        m_autoExposureAdaptShader = renderSystem.LoadEngineComputeShader("AutoExposureAdaptCS");
        if (m_autoExposureCellsShader == nullptr || m_autoExposureAdaptShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the auto exposure compute shaders are not loaded.");
            Finalize();
            return false;
        }
        if (m_prefilterShader == nullptr || m_downsampleShader == nullptr || m_upsampleShader == nullptr || m_compositeShader == nullptr || m_fxaaShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard post effect shaders are not loaded.");
            Finalize();
            return false;
        }
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_whiteTexture = &renderSystem.GetWhiteTexture();
        m_renderSystem = &renderSystem;
        m_device = &device;
        // メインの視点の組を、今の出力の大きさで作る（編集用の視点の組は、最初の OnResize で作る。8c-2）
        if (!CreateBloomLevels(RenderViewId::Main, renderSystem.GetOutputWidth(), renderSystem.GetOutputHeight()) ||
            !CreateFxaaTarget(RenderViewId::Main, renderSystem.GetOutputWidth(), renderSystem.GetOutputHeight())) {
            Finalize();
            return false;
        }
        // 自動の露出のバッファは、出力の大きさによらないので、両方の視点の分をここで作る（主のスレッドで、フレームの外。9e5c）
        for (const RenderViewId view : { RenderViewId::Main, RenderViewId::Editor }) {
            ViewTargets& viewTargets = m_viewTargets[static_cast<std::size_t>(view)];
            if (!CreateAutoExposureBuffers(device, view, viewTargets.m_autoExposureCells, viewTargets.m_autoExposureValues)) {
                Finalize();
                return false;
            }
        }
        if (m_pipelineStates->FindOrCreateCompute(*m_autoExposureCellsShader) == nullptr || m_pipelineStates->FindOrCreateCompute(*m_autoExposureAdaptShader) == nullptr) {
            Finalize();
            return false; // Error は PipelineStateCache が出す
        }
        // よく使う PSO を作っておく（最初のフレームの遅れを避ける）。抽出と縮小は段の形式、拡大は段の形式の加算、合成は裏のバッファと中間の的、FXAA は裏のバッファ
        const auto createPipelineState = [this](const Shader& shader, BlendStateType blend, DXGI_FORMAT colorFormat, DXGI_FORMAT depthFormat) {
            PipelineStateKey key{};
            key.m_shader = &shader;
            key.m_shaderVersion = shader.GetVersion();
            key.m_rasterizer = RasterizerStateType::CullBack;
            key.m_depthStencil = DepthStencilStateType::ReadOnly;
            key.m_blend = blend;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = colorFormat;
            key.m_depthFormat = depthFormat;
            return m_pipelineStates->FindOrCreate(key) != nullptr;
        };
        const ViewTargets& targets = m_viewTargets[static_cast<std::size_t>(RenderViewId::Main)];
        const DXGI_FORMAT levelFormat = targets.m_bloomLevels[0].GetColorFormat();
        const DXGI_FORMAT fxaaFormat = targets.m_fxaaTarget.GetColorFormat();
        if (!createPipelineState(*m_prefilterShader, BlendStateType::Opaque, levelFormat, DXGI_FORMAT_UNKNOWN) ||
            !createPipelineState(*m_downsampleShader, BlendStateType::Opaque, levelFormat, DXGI_FORMAT_UNKNOWN) ||
            !createPipelineState(*m_upsampleShader, BlendStateType::Additive, levelFormat, DXGI_FORMAT_UNKNOWN) ||
            !createPipelineState(*m_compositeShader, BlendStateType::Opaque, GraphicsDevice::kBackBufferFormat, GraphicsDevice::kDepthFormat) ||
            !createPipelineState(*m_compositeShader, BlendStateType::Opaque, fxaaFormat, DXGI_FORMAT_UNKNOWN) ||
            !createPipelineState(*m_fxaaShader, BlendStateType::Opaque, GraphicsDevice::kBackBufferFormat, GraphicsDevice::kDepthFormat)) {
            Finalize();
            return false; // Error は PipelineStateCache が出す
        }
        // 途中で失敗したときは知らせない（知らせが無ければ、SceneTargetPass は的に切り替えない）
        m_sceneTargetPass->SetPostEffectPassAvailable();
#if ENGINE_DEBUG_TOOLS
        // 途中の的の窓に、メインの視点のブルームの段 5 つ（線形の色）と FXAA の中間の的（見た目の色）を出す（9e1 の a⑤。描かないフレームは、前に描いた中身のまま）
        for (std::size_t level = 0; level < kBloomLevelCount; ++level) {
            renderSystem.RegisterDebugTarget({ "BloomLevel" + std::to_string(level), DebugTargetViewMode::LinearColor, [this, level] {
                                                  RenderTarget& target = m_viewTargets[static_cast<std::size_t>(RenderViewId::Main)].m_bloomLevels[level];
                                                  return target.IsCreated() ? DebugTargetSource{ &target.GetColor(), target.GetColorSrvIndex(), target.GetDesc().m_width, target.GetDesc().m_height } : DebugTargetSource{};
                                              } });
        }
        // 「光」の窓に出す自動の露出の値（倍率と平均の明るさ。数フレーム遅れて読む。9e5c）
        renderSystem.RegisterDebugReadback("AutoExposure.Main", [this] { return m_viewTargets[static_cast<std::size_t>(RenderViewId::Main)].m_autoExposureValues.get(); });
        renderSystem.RegisterDebugReadback("AutoExposure.Editor", [this] { return m_viewTargets[static_cast<std::size_t>(RenderViewId::Editor)].m_autoExposureValues.get(); });
        renderSystem.RegisterDebugTarget({ "FxaaTarget", DebugTargetViewMode::DisplayColor, [this] {
                                              RenderTarget& target = m_viewTargets[static_cast<std::size_t>(RenderViewId::Main)].m_fxaaTarget;
                                              return target.IsCreated() ? DebugTargetSource{ &target.GetColor(), target.GetColorSrvIndex(), target.GetDesc().m_width, target.GetDesc().m_height } : DebugTargetSource{};
                                          } });
#endif
        return true;
    }

    void PostEffectPass::Finalize() {
        // 借りた SceneTargetPass には触らない（終える順と壊す順によらず安全にする。対の印は SceneTargetPass が自分の Finalize で消す）
        for (ViewTargets& targets : m_viewTargets) {
            for (RenderTarget& level : targets.m_bloomLevels) {
                level.Destroy();
            }
            targets.m_fxaaTarget.Destroy();
            targets.m_autoExposureCells.reset();
            targets.m_autoExposureValues.reset();
            targets.m_hasAutoExposureHistory = false;
            targets.m_hasWarnedResizeFailure = false;
            targets.m_hasWarnedFxaaTargetFailure = false;
        }
        m_pipelineStates = nullptr;
        m_whiteTexture = nullptr;
        m_autoExposureAdaptShader.reset();
        m_autoExposureCellsShader.reset();
        m_renderSystem = nullptr;
        m_graph.Reset();
        m_hasReportedGraphError = false;
        m_fxaaShader.reset();
        m_compositeShader.reset();
        m_upsampleShader.reset();
        m_downsampleShader.reset();
        m_prefilterShader.reset();
        m_device = nullptr;
    }

    // PostEffectCB の g_toneMappingMode には ToneMappingMode の値をそのまま書くので、ToneMapping.hlsli の TONE_MAPPING_* と同じ値にしておく（9e1）
    static_assert(static_cast<std::uint32_t>(ToneMappingMode::None) == 0 && static_cast<std::uint32_t>(ToneMappingMode::Shoulder) == 1 &&
            static_cast<std::uint32_t>(ToneMappingMode::Filmic) == 2,
        "ToneMappingMode must match TONE_MAPPING_* in ToneMapping.hlsli.");

    void PostEffectPass::Draw(RenderContext& context) {
        RenderTarget* const sceneTarget = m_sceneTargetPass->FindActiveTarget(context);
        if (sceneTarget == nullptr) {
            return;
        }
        // パスの並びの誤り（SceneTargetPass が ShadowPass の前にある、間のパスが描く先を替えた、など）を見つける: 今の描く先は場面の的のはず
        // （D3D11 の OMGetRenderTargets の代わりに、RenderContext が覚えている今の描く先を見る）
        ENGINE_ASSERT(context.m_target == sceneTarget, "PostEffectPass must be drawn onto the scene target (register SceneTargetPass after ShadowPass, and PostEffectPass after the scene passes).");
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        ResourceStateTracker& tracker = context.m_stateTracker;
        const PostEffectSettings& settings = context.GetView().m_postEffects;
        // 段と中間の的は、今の視点の組（8c-2）
        ViewTargets& targets = m_viewTargets[static_cast<std::size_t>(context.m_viewFrame.m_id)];
        const bool shouldDrawBloom = settings.m_isBloomEnabled && HasAllBloomLevels(targets);
        PostEffectCB constants;
        constants.g_bloomThreshold = settings.m_bloomThreshold;
        constants.g_bloomIntensity = shouldDrawBloom ? settings.m_bloomIntensity : 0.0f;
        constants.g_bloomShowOnly = shouldDrawBloom && settings.m_shouldShowBloomOnly ? 1u : 0u;
        constants.g_toneMappingMode = static_cast<std::uint32_t>(settings.m_toneMappingMode);
        constants.g_exposure = settings.m_exposure;
        constants.g_toneMappingShoulderStart = settings.m_toneMappingShoulderStart;
        constants.g_ditherEnabled = settings.m_isDitherEnabled ? 1u : 0u;
        // 膝・彩度・粒・ガンマの値（既定の 0、1、0、1 では、シェーダーが式を通さない）
        constants.g_bloomSoftKnee = settings.m_bloomSoftKnee;
        constants.g_saturation = settings.m_saturation;
        constants.g_filmGrain = settings.m_filmGrain;
        constants.g_outputGamma = settings.m_outputGamma;
        // 自動の露出（9e5c）: on の視点だけ、値のバッファの倍率を露出に掛ける（off の視点は、次に on にしたとき、すぐ合わせる）
        const bool shouldUseAutoExposure = settings.m_isAutoExposureEnabled && targets.m_autoExposureValues != nullptr && targets.m_autoExposureCells != nullptr;
        if (!shouldUseAutoExposure) {
            targets.m_hasAutoExposureHistory = false;
        }
        constants.g_autoExposureEnabled = shouldUseAutoExposure ? 1u : 0u;
        constants.g_autoExposureBufferIndex = shouldUseAutoExposure ? targets.m_autoExposureValues->GetSrvIndex() : 0u;
        // 夜の青み（9e5c。色は見た目の色から線形の値へ直して書く。FW12-COL-001）
        constants.g_nightTintStrength = settings.m_nightTintStrength;
        constants.g_nightTintStart = settings.m_nightTintStart;
        constants.g_nightTintFull = settings.m_nightTintFull;
        constants.g_nightTintColor = ToShaderColor(settings.m_nightTintColor);
        if (!m_constants.WriteAndBind(context.m_device.GetUploadRing(), commandList, kRootParameterPostEffectCB, constants)) {
            // リングが溢れた（Error は UploadRing が出す）。合成できないので、描く先だけを出力へ戻す（このフレームは消す色の画面）
            context.BindBackBuffer();
            return;
        }
        // 前のパスに頼らず、三角形の列を置く（頂点バッファは置かない。FullScreenVS は SV_VertexID だけを読む）
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        // 多重サンプル（MSAA）の場面は、1 サンプルの色の的へ解決してから読む（画面に出る色に合わせて平均する自作の解決。区切りは MsaaResolve。9aa）。1 サンプルの場面は、
        // 場面の的をそのまま読む（何も記録しない）。解決の後の描く先は解決の的（この後の段が、自分の描く先を置く）
        // パストレースの視点（PT0）は、PathTracePass が書いた 1 サンプルの平均の的を、場面の色の代わりに読む（解決は通らない。場面の的は消しただけで読まない）
        RenderTarget& sceneColor = context.m_sceneColorOverride != nullptr ? *context.m_sceneColorOverride : m_sceneTargetPass->ResolveColor(context, *sceneTarget);
        const bool shouldDrawFxaa = settings.m_isFxaaEnabled && targets.m_fxaaTarget.IsCreated();
        // 自動の露出（9e5c）: 合成が読む入力（パストレースの視点は、その平均の的）を測り、値のバッファの倍率を合わせる（Render Graph の道でも今の道でも）
        if (shouldUseAutoExposure) {
            const GpuMarkerScope marker(context.m_device, context.m_commandList, L"AutoExposure");
            DispatchAutoExposure(context, targets, sceneColor, settings);
        }

        // Render Graph の道（Backlog 16）。組み立てで誤りを見つけたフレームは、下の今の道で描く
        const bool isMainView = context.m_viewFrame.m_id == RenderViewId::Main;
        if (m_renderSystem->IsRenderGraphEnabled()) {
            if (DrawWithGraph(context, targets, sceneColor, shouldDrawBloom, shouldDrawFxaa)) {
                if (shouldUseAutoExposure) {
                    // 値のバッファは、パスの外では COMMON に置き、ためた遷移はパスの中で出し切る（今の道の終わりと同じ）
                    tracker.Transition(targets.m_autoExposureValues->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
                    tracker.Flush(commandList);
                }
                return;
            }
        }
        else if (isMainView) {
            m_renderSystem->GetRenderGraphSnapshot().m_isEnabled = false;
        }

        if (shouldDrawBloom) {
            {
                // 抽出: 場面の色 → 0 段
                const GpuMarkerScope marker(context.m_device, context.m_commandList, L"BloomPrefilter");
                DrawToLevel(context, *m_prefilterShader, BlendStateType::Opaque, targets.m_bloomLevels[0], sceneColor);
            }
            {
                // 縮小: i - 1 段 → i 段
                const GpuMarkerScope marker(context.m_device, context.m_commandList, L"BloomDownsample");
                for (std::size_t i = 1; i < kBloomLevelCount; ++i) {
                    DrawToLevel(context, *m_downsampleShader, BlendStateType::Opaque, targets.m_bloomLevels[i], targets.m_bloomLevels[i - 1]);
                }
            }
            {
                // 拡大: i 段を、1 つ大きい i - 1 段へ加算で足す（PS は A = 1 を出すので、色は ONE / ONE と同じ。段の A は変えない）。
                // i - 1 段は縮小で読んだ後の PIXEL_SHADER_RESOURCE から RENDER_TARGET へ戻る（遷移では中身は消えない）
                const GpuMarkerScope marker(context.m_device, context.m_commandList, L"BloomUpsample");
                for (std::size_t i = kBloomLevelCount - 1; i > 0; --i) {
                    DrawToLevel(context, *m_upsampleShader, BlendStateType::Additive, targets.m_bloomLevels[i - 1], targets.m_bloomLevels[i]);
                }
            }
        }

        // 合成: 場面の色 + 0 段 × 強さ → 出口の色（トーンマップ、ディザ）を、FXAA が off なら出力へ、on なら 8 ビットの中間の的へ（ブルームを
        // 描かないフレーム（off か、段が無い）は、強さ 0 で場面の色に出口の色だけを掛けて出す。合成を描かないと画面に何も出ないため。そのとき番号 6 には
        // 1×1 の白を置く（場面の色を置くと、場面の的の inf × 0 が NaN になって黒く出る）。場面はいつも場面の的に描くので（9e1）、ブルームの無いカメラは、
        // 毎フレームこの道を通る）
        {
            const GpuMarkerScope marker(context.m_device, context.m_commandList, L"Composite");
            tracker.Transition(sceneColor.GetColor(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            if (shouldDrawBloom) {
                tracker.Transition(targets.m_bloomLevels[0].GetColor(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            }
            DrawComposite(context, targets, sceneColor, shouldDrawBloom, shouldDrawFxaa);
        }

        // FXAA: 中間の的（番号 5）を読んで、縁を和らげて出力へ（中間の的を読む状態へ遷移させてから、描く先を出力に戻す）
        if (shouldDrawFxaa) {
            const GpuMarkerScope marker(context.m_device, context.m_commandList, L"Fxaa");
            tracker.Transition(targets.m_fxaaTarget.GetColor(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            DrawFxaa(context, targets);
        }
        if (shouldUseAutoExposure) {
            // 値のバッファは、パスの外では COMMON に置く（GpuBuffer の状態の決まり）。パスがためた遷移は、パスの中で出し切る（RenderSystem がアサートで見る）
            tracker.Transition(targets.m_autoExposureValues->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
            tracker.Flush(commandList);
        }
        // ここで描く先は出力（Release は裏のバッファ、Debug のメインの視点は最後の的、編集用の視点は編集用の的。8c-1、8c-2）。このフレームで読んだ場面の色
        // （多重サンプルの場面は、描く的と解決した色の的の両方）、段、中間の的は PIXEL_SHADER_RESOURCE（場面の深度は DEPTH_WRITE のまま。読まない）
    }

    void PostEffectPass::DrawComposite(RenderContext& context, ViewTargets& targets, RenderTarget& sceneColor, bool shouldDrawBloom, bool shouldDrawFxaa) const {
        if (shouldDrawFxaa) {
            context.BindTarget(targets.m_fxaaTarget);
        }
        else {
            context.BindBackBuffer();
        }
        SetTexture(context.m_commandList, kPostEffectSourceTextureSlot, sceneColor.GetColorSrvIndex());
        SetTexture(context.m_commandList, kBloomTextureSlot, shouldDrawBloom ? targets.m_bloomLevels[0].GetColorSrvIndex() : m_whiteTexture->GetSrvIndex());
        DrawFullScreen(context, *m_compositeShader, BlendStateType::Opaque);
    }

    void PostEffectPass::DrawFxaa(RenderContext& context, ViewTargets& targets) const {
        context.BindBackBuffer();
        SetTexture(context.m_commandList, kPostEffectSourceTextureSlot, targets.m_fxaaTarget.GetColorSrvIndex());
        DrawFullScreen(context, *m_fxaaShader, BlendStateType::Opaque);
    }

    bool PostEffectPass::DrawWithGraph(RenderContext& context, ViewTargets& targets, RenderTarget& sceneColor, bool shouldDrawBloom, bool shouldDrawFxaa) {
        // 資源の名前は、途中の的の一覧の名前と同じにする（表示で見ている的の寿命を延ばすため）。パスの名前は窓に出す
        static constexpr std::array<std::string_view, kBloomLevelCount> kLevelNames = { "BloomLevel0", "BloomLevel1", "BloomLevel2", "BloomLevel3", "BloomLevel4" };
        static constexpr std::array<std::string_view, kBloomLevelCount> kDownsampleNames = { "", "BloomDownsample1", "BloomDownsample2", "BloomDownsample3", "BloomDownsample4" };
        static constexpr std::array<std::string_view, kBloomLevelCount> kUpsampleNames = { "BloomUpsample0", "BloomUpsample1", "BloomUpsample2", "BloomUpsample3", "" };
        using Access = RenderGraphAccess;
        RenderGraph& graph = m_graph;
        graph.Reset();
        const RenderGraph::Handle scene = graph.ImportResource("SceneColor", &sceneColor.GetColor());
        const RenderGraph::Handle output = graph.ImportResource("Output", nullptr); // 出力の遷移は BindBackBuffer に任せる
        std::array<RenderGraph::Handle, kBloomLevelCount> levels{};
        if (shouldDrawBloom) {
            for (std::size_t i = 0; i < kBloomLevelCount; ++i) {
                levels[i] = graph.AddTransient(kLevelNames[i], targets.m_bloomLevels[i].GetColor());
            }
        }
        const RenderGraph::Handle fxaa = shouldDrawFxaa ? graph.AddTransient("FxaaTarget", targets.m_fxaaTarget.GetColor()) : output;

        if (shouldDrawBloom) {
            // 抽出: 場面の色 → 0 段
            graph.AddPass("BloomPrefilter", L"BloomPrefilter", { { scene, Access::Read }, { levels[0], Access::Write } }, [this, &targets, &sceneColor](RenderContext& c) {
                DrawToLevel(c, *m_prefilterShader, BlendStateType::Opaque, targets.m_bloomLevels[0], sceneColor);
            });
            // 縮小: i - 1 段 → i 段（区切りは今の道と同じく、4 つで 1 つ）
            for (std::size_t i = 1; i < kBloomLevelCount; ++i) {
                graph.AddPass(kDownsampleNames[i], L"BloomDownsample", { { levels[i - 1], Access::Read }, { levels[i], Access::Write } }, [this, &targets, i](RenderContext& c) {
                    DrawToLevel(c, *m_downsampleShader, BlendStateType::Opaque, targets.m_bloomLevels[i], targets.m_bloomLevels[i - 1]);
                });
            }
            // 拡大: i 段を、1 つ大きい i - 1 段へ加算で足す（i - 1 段は縮小で書いた中身を読むので Accumulate）
            for (std::size_t i = kBloomLevelCount - 1; i > 0; --i) {
                graph.AddPass(kUpsampleNames[i - 1], L"BloomUpsample", { { levels[i], Access::Read }, { levels[i - 1], Access::Accumulate } }, [this, &targets, i](RenderContext& c) {
                    DrawToLevel(c, *m_upsampleShader, BlendStateType::Additive, targets.m_bloomLevels[i - 1], targets.m_bloomLevels[i]);
                });
            }
        }
        // 合成: 場面の色 + 0 段 → 中間の的か出力
        const auto composite = [this, &targets, &sceneColor, shouldDrawBloom, shouldDrawFxaa](RenderContext& c) {
            DrawComposite(c, targets, sceneColor, shouldDrawBloom, shouldDrawFxaa);
        };
        if (shouldDrawBloom) {
            graph.AddPass("Composite", L"Composite", { { scene, Access::Read }, { levels[0], Access::Read }, { fxaa, Access::Write } }, composite);
        }
        else {
            graph.AddPass("Composite", L"Composite", { { scene, Access::Read }, { fxaa, Access::Write } }, composite);
        }
        // FXAA: 中間の的 → 出力
        if (shouldDrawFxaa) {
            graph.AddPass("Fxaa", L"Fxaa", { { fxaa, Access::Read }, { output, Access::Write } }, [this, &targets](RenderContext& c) { DrawFxaa(c, targets); });
        }

        // 途中の的の窓と Game の窓の「表示」で見ている的は、寿命を最後のパスまで延ばす（表示のパスがグラフの後で読む。メインの視点だけ）
        const bool isMainView = context.m_viewFrame.m_id == RenderViewId::Main;
#if ENGINE_DEBUG_TOOLS
        if (isMainView) {
            const std::span<const DebugTargetEntry> entries = m_renderSystem->GetDebugTargets();
            for (const DebugTargetViewChannel channel : { DebugTargetViewChannel::Panel, DebugTargetViewChannel::GameView }) {
                const int index = m_renderSystem->GetDebugTargetViewRequest(channel).m_index;
                if (index >= 0 && static_cast<std::size_t>(index) < entries.size()) {
                    graph.ExtendLifetime(entries[static_cast<std::size_t>(index)].m_name);
                }
            }
        }
#endif

        const bool isExecuted = graph.Execute(context);
        if (isMainView) {
            RenderGraphSnapshot& snapshot = m_renderSystem->GetRenderGraphSnapshot();
            graph.WriteSnapshot(snapshot);
            snapshot.m_isEnabled = isExecuted;
        }
        if (!isExecuted && !m_hasReportedGraphError) {
            ENGINE_LOG_ERROR(std::format("the render graph of the post effects is invalid: {}. The frame is drawn without the render graph.",
                GetRenderGraphErrorName(graph.GetCompileResult().m_error)));
            m_hasReportedGraphError = true;
        }
        return isExecuted;
    }

    void PostEffectPass::OnResize(RenderViewId view, int width, int height) {
        if (m_device == nullptr || view >= RenderViewId::Count) {
            return;
        }
        // view の視点の組を作り直す（編集用の視点の組は、最初の呼び出しで作る。8c-2）
        ViewTargets& targets = m_viewTargets[static_cast<std::size_t>(view)];
        const bool isReady = CreateBloomLevels(view, width, height);
        if (!isReady && !targets.m_hasWarnedResizeFailure) {
            ENGINE_LOG_WARN(std::format("the bloom levels ({} view) cannot be resized for {} x {}; bloom is skipped until they can be.", GetRenderViewName(view), width, height));
        }
        targets.m_hasWarnedResizeFailure = !isReady;
        // 中間の的は、ブルームの段と別に知らせる（FXAA だけを飛ばし、合成は出力へ直に出す）
        const bool isFxaaTargetReady = CreateFxaaTarget(view, width, height);
        if (!isFxaaTargetReady && !targets.m_hasWarnedFxaaTargetFailure) {
            ENGINE_LOG_WARN(std::format("the FXAA target ({} view) cannot be resized to {} x {}; FXAA is skipped until it can be.", GetRenderViewName(view), width, height));
        }
        targets.m_hasWarnedFxaaTargetFailure = !isFxaaTargetReady;
    }

    bool PostEffectPass::CreateBloomLevels(RenderViewId view, int width, int height) {
        // 資源の名前（PIX と RenderDoc で見分ける）は、視点ごとに分ける（8c-2）
        static constexpr std::array<const wchar_t*, kBloomLevelCount> kMainLevelNames = { L"BloomLevel0", L"BloomLevel1", L"BloomLevel2", L"BloomLevel3", L"BloomLevel4" };
        static constexpr std::array<const wchar_t*, kBloomLevelCount> kEditorLevelNames = { L"BloomLevel0Editor", L"BloomLevel1Editor", L"BloomLevel2Editor", L"BloomLevel3Editor", L"BloomLevel4Editor" };
        const std::array<const wchar_t*, kBloomLevelCount>& levelNames = view == RenderViewId::Editor ? kEditorLevelNames : kMainLevelNames;
        ViewTargets& targets = m_viewTargets[static_cast<std::size_t>(view)];
        std::uint32_t levelWidth = static_cast<std::uint32_t>(width);
        std::uint32_t levelHeight = static_cast<std::uint32_t>(height);
        bool isReady = true;
        for (std::size_t i = 0; i < kBloomLevelCount; ++i) {
            RenderTarget& level = targets.m_bloomLevels[i];
            levelWidth = HalveLevelSize(levelWidth);
            levelHeight = HalveLevelSize(levelHeight);
            // 前の作り直しに失敗した段は、形式を忘れているので Create で作る（RenderTarget::Resize の決まり）
            const bool isLevelReady = level.IsCreated() ? level.Resize(*m_device, levelWidth, levelHeight)
                                                        : level.Create(*m_device, { levelWidth, levelHeight, RenderTargetColorFormat::Rgba16Float, RenderTargetDepthFormat::None }, levelNames[i]);
            isReady = isReady && isLevelReady;
        }
        return isReady;
    }

    bool PostEffectPass::CreateFxaaTarget(RenderViewId view, int width, int height) {
        ViewTargets& targets = m_viewTargets[static_cast<std::size_t>(view)];
        // 前の作り直しに失敗した的は、形式を忘れているので Create で作る（RenderTarget::Resize の決まり）
        const std::uint32_t targetWidth = static_cast<std::uint32_t>(width);
        const std::uint32_t targetHeight = static_cast<std::uint32_t>(height);
        return targets.m_fxaaTarget.IsCreated() ? targets.m_fxaaTarget.Resize(*m_device, targetWidth, targetHeight)
                                                : targets.m_fxaaTarget.Create(*m_device, { targetWidth, targetHeight, RenderTargetColorFormat::Rgba8Unorm, RenderTargetDepthFormat::None }, view == RenderViewId::Editor ? L"FxaaTargetEditor" : L"FxaaTarget");
    }

    const GpuBuffer* PostEffectPass::GetAutoExposureValues(RenderViewId view) const {
        return view < RenderViewId::Count ? m_viewTargets[static_cast<std::size_t>(view)].m_autoExposureValues.get() : nullptr;
    }

    void PostEffectPass::DispatchAutoExposure(RenderContext& context, ViewTargets& targets, RenderTarget& sceneColor, const PostEffectSettings& settings) const {
        ResourceStateTracker& tracker = context.m_stateTracker;
        GpuBuffer& cells = *targets.m_autoExposureCells;
        GpuBuffer& values = *targets.m_autoExposureValues;
        // すぐ合わせるか: on にした最初のフレームか、前のフレームにこの視点を描かなかったとき（Debug の Scene の窓を閉じていた間など）
        const std::uint64_t frame = Time::GetFrameCount();
        const bool shouldReset = !targets.m_hasAutoExposureHistory || frame != targets.m_lastAutoExposureFrame + 1;
        targets.m_lastAutoExposureFrame = frame;
        targets.m_hasAutoExposureHistory = true;
        AutoExposureCB constants;
        constants.g_autoExposureSourceWidth = sceneColor.GetDesc().m_width;
        constants.g_autoExposureSourceHeight = sceneColor.GetDesc().m_height;
        constants.g_autoExposureDeltaTime = shouldReset ? 0.0f : Time::GetUnscaledDeltaTime();
        constants.g_autoExposureReset = shouldReset ? 1u : 0u;
        constants.g_autoExposureMinScale = settings.m_autoExposureMinScale;
        constants.g_autoExposureMaxScale = settings.m_autoExposureMaxScale;
        constants.g_autoExposureSpeedUp = settings.m_autoExposureSpeedUp;
        constants.g_autoExposureSpeedDown = settings.m_autoExposureSpeedDown;
        const std::array<std::uint32_t, kAutoExposureIndexCount> indices = { sceneColor.GetColorSrvIndex(), cells.GetUavIndex(), values.GetUavIndex() };
        const std::span<const std::byte> constantBytes = std::as_bytes(std::span<const AutoExposureCB>(&constants, 1));
        // 測る的を計算で読む状態へ、2 つのバッファを書く状態へ（遷移は、最初の DispatchCompute が出す）
        tracker.Transition(sceneColor.GetColor(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        tracker.Transition(cells.GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        tracker.Transition(values.GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        ID3D12PipelineState* const cellsPipelineState = m_pipelineStates->FindOrCreateCompute(*m_autoExposureCellsShader);
        ID3D12PipelineState* const adaptPipelineState = m_pipelineStates->FindOrCreateCompute(*m_autoExposureAdaptShader);
        if (context.BindComputePipeline(cellsPipelineState) && context.SetComputeConstants(constantBytes)) {
            context.SetComputeIndices(indices);
            context.DispatchCompute(kAutoExposureCellCountX, kAutoExposureCellCountY);
            // 枠の列を書き終えてから読む
            tracker.UnorderedAccessBarrier(cells.GetTrackedResource());
            if (context.BindComputePipeline(adaptPipelineState) && context.SetComputeConstants(constantBytes)) {
                context.SetComputeIndices(indices);
                context.DispatchCompute(1);
            }
        }
        // 流せなかったとき（PSO が作れない、リングが溢れた。Error はそれぞれが出す）も、値のバッファは前の倍率のまま読む
        tracker.Transition(cells.GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        tracker.Transition(values.GetTrackedResource(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }

    bool PostEffectPass::HasAllBloomLevels(const ViewTargets& targets) {
        return std::all_of(targets.m_bloomLevels.begin(), targets.m_bloomLevels.end(), [](const RenderTarget& level) { return level.IsCreated(); });
    }

    void PostEffectPass::DrawToLevel(RenderContext& context, const Shader& shader, BlendStateType blend, RenderTarget& target, RenderTarget& source) const {
        // 読む側を PIXEL_SHADER_RESOURCE へ（BindTarget が、描く側の RENDER_TARGET への遷移と一緒に、1 回の ResourceBarrier で出す）
        context.m_stateTracker.Transition(source.GetColor(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindTarget(target);
        // 番号 5 に読む的を置く（読む状態へのバリアは BindTarget が出した）。前の段で読んだ的を次の段で描く先にしてよいのは、読んだ Draw が
        // バリアで終わり、描く前に番号 5 を置き直すから（最初の拡大の 3 段がそれ）
        SetTexture(context.m_commandList, kPostEffectSourceTextureSlot, source.GetColorSrvIndex());
        DrawFullScreen(context, shader, blend);
    }

    void PostEffectPass::DrawFullScreen(RenderContext& context, const Shader& shader, BlendStateType blend) const {
        PipelineStateKey key{};
        key.m_shader = &shader;
        key.m_shaderVersion = shader.GetVersion();
        key.m_rasterizer = RasterizerStateType::CullBack; // 全画面の三角形は画面の上で時計回り（表）
        key.m_depthStencil = DepthStencilStateType::ReadOnly;
        key.m_blend = blend;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
        if (pipelineState == nullptr) {
            return; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）
        }
        context.m_commandList->SetPipelineState(pipelineState);
        context.m_commandList->DrawInstanced(kFullScreenVertexCount, 1, 0, 0);
    }
} // namespace Engine
