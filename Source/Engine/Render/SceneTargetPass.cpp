#include "Engine/Render/SceneTargetPass.h"

#include <cstdint>
#include <cstring>
#include <format>
#include <optional>

#include "Engine/Graphics/GpuMarkerScope.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/ColorSpace.h"

namespace Engine {
    namespace {
        /// @brief 全画面の三角形の頂点の数（FullScreenVS が SV_VertexID 0〜2 から作る）。
        constexpr UINT kFullScreenVertexCount = 3;

        /// @brief 視点ごとの場面を描く的の、資源の名前の頭（PIX と RenderDoc で見分ける。RenderViewId の順。8c-2）。
        constexpr std::array<const wchar_t*, static_cast<std::size_t>(RenderViewId::Count)> kSceneTargetNames = { L"SceneTarget", L"SceneTargetEditor" };

        /// @brief 視点ごとの、解決した 2 つの的の資源の名前の頭（色だけの的と深度だけの的なので、資源の名前はメインの視点が SceneResolveColor と SceneResolveDepth、
        ///        編集用の視点が SceneResolveEditorColor と SceneResolveEditorDepth になる。9aa、8c-2）。
        constexpr std::array<const wchar_t*, static_cast<std::size_t>(RenderViewId::Count)> kResolveTargetNames = { L"SceneResolve", L"SceneResolveEditor" };

        /// @brief 場面の的の大きさと形式（1 を超える値を残す色と、裏のバッファの深度と同じ精度の深度）と消す色とサンプルの数。
        /// @param clearColor RenderView のクリア色（見た目の色）。的を消す値（最適な消す値も同じ値）は、シェーダーの値に直した物（ToShaderColor。9e1）
        [[nodiscard]] RenderTargetDesc MakeSceneTargetDesc(int width, int height, const std::array<float, 4>& clearColor, std::uint32_t sampleCount) {
            RenderTargetDesc desc{ static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), RenderTargetColorFormat::Rgba16Float, RenderTargetDepthFormat::Depth24Stencil8,
                ToShaderColor(clearColor) };
            desc.m_sampleCount = sampleCount;
            return desc;
        }

        /// @brief 解決の全画面の三角形の PSO の鍵（裏を消す + 混ぜない + 三角形 + 描く先の形式。描く先は 1 サンプル。版はシェーダーの今の版）。
        /// @param depthStencil 色の解決は ReadOnly（描く先に深度が無いので、PSO は深度を使わない）、深度の解決は ReadWrite（SV_Depth を LESS_EQUAL で比べて書く）
        [[nodiscard]] PipelineStateKey MakeResolvePipelineStateKey(const Shader& shader, DepthStencilStateType depthStencil, DXGI_FORMAT colorFormat, DXGI_FORMAT depthFormat) {
            PipelineStateKey key{};
            key.m_shader = &shader;
            key.m_shaderVersion = shader.GetVersion();
            key.m_rasterizer = RasterizerStateType::CullBack; // 全画面の三角形は画面の上で時計回り（表）
            key.m_depthStencil = depthStencil;
            key.m_blend = BlendStateType::Opaque;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = colorFormat;
            key.m_depthFormat = depthFormat;
            key.m_sampleCount = 1;
            return key;
        }

        /// @brief 今の描く先（解決の的）に、shader の全画面の三角形を、番号 5 に source の SRV の枡の番号を置いて描く。
        void DrawResolve(RenderContext& context, PipelineStateCache& pipelineStates, const Shader& shader, DepthStencilStateType depthStencil, std::uint32_t sourceSrvIndex) {
            // シェーダーの読み直しで版が進んだら、ここで新しい版の PSO を作る
            ID3D12PipelineState* const pipelineState =
                pipelineStates.FindOrCreate(MakeResolvePipelineStateKey(shader, depthStencil, context.GetTargetColorFormat(), context.GetTargetDepthFormat()));
            if (pipelineState == nullptr) {
                return; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）
            }
            // 前のパスに頼らず、三角形の列と番号 5 を置く（頂点バッファは置かない。FullScreenVS は SV_VertexID だけを読む）
            ID3D12GraphicsCommandList* const commandList = context.m_commandList;
            commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, sourceSrvIndex, kPostEffectSourceTextureSlot);
            commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            commandList->SetPipelineState(pipelineState);
            commandList->DrawInstanced(kFullScreenVertexCount, 1, 0, 0);
        }

        /// @brief 生きている間、解決の段の GPU のマーカーの区切りと GPU の時間の区切りを開く RAII の部品（「描画の時間」に、解決の GPU の時間の行が出る。
        ///        CPU の時間は、呼んだパスの行に入る）。
        class ResolveSectionScope final {
        public:
            [[nodiscard]] ResolveSectionScope(RenderContext& context, const wchar_t* name)
                : m_context(context), m_marker(context.m_device, context.m_commandList, name), m_gpuSection(context.m_device.BeginGpuTiming(context.m_commandList, name)) {}
            ~ResolveSectionScope() { m_context.m_device.EndGpuTiming(m_context.m_commandList, m_gpuSection); }
            ResolveSectionScope(const ResolveSectionScope&) = delete;
            ResolveSectionScope& operator=(const ResolveSectionScope&) = delete;

        private:
            RenderContext& m_context;
            GpuMarkerScope m_marker;
            std::optional<std::uint32_t> m_gpuSection;
        };

        /// @brief 組の 3 つの的を手放す（どれかを作れなかったときと、Finalize）。
        void ReleaseViewTargets(RenderTarget& sceneTarget, RenderTarget& resolvedColorTarget, RenderTarget& resolvedDepthTarget) {
            sceneTarget.Destroy();
            resolvedColorTarget.Destroy();
            resolvedDepthTarget.Destroy();
        }
    } // namespace

    SceneTargetPass::~SceneTargetPass() { Finalize(); }

    bool SceneTargetPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        m_colorResolveShader = renderSystem.GetStandardShader(StandardShader::MsaaResolve);
        m_depthResolveShader = renderSystem.GetStandardShader(StandardShader::MsaaDepthResolve);
        if (m_colorResolveShader == nullptr || m_depthResolveShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard MSAA resolve shaders are not loaded.");
            Finalize();
            return false;
        }
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_device = &device;
        // 消す色は RenderView の既定で作っておく（カメラの消す色が違えば、その視点を最初に描くフレームで作り直す）。サンプルの数は描き方の設定（9aa。どの視点も同じ）。
        // 編集用の視点の組（8c-2）は、最初の OnResize で作る
        for (ViewTarget& viewTarget : m_viewTargets) {
            viewTarget.m_clearColor = RenderView{}.m_clearColor;
        }
        m_sampleCount = renderSystem.GetMsaaSampleCount();
#if ENGINE_DEBUG_TOOLS
        // 途中の的の窓に、メインの視点の場面の色と深度を出す（9e1 の a⑤）。多重サンプルの的は直に読まず、解決した 1 サンプルの的を出す（FW12-GPU-012。色はこのフレームの
        // 合成の前に解決した物。多重サンプルの深度は、このフレームに AO が解決したときだけ出す。前のフレームの古い深度と、まだ書いていない的は出さない）
        renderSystem.RegisterDebugTarget({ "SceneColor", DebugTargetViewMode::LinearColor, [this] {
                                              ViewTarget& target = m_viewTargets[static_cast<std::size_t>(RenderViewId::Main)];
                                              RenderTarget& source = m_sampleCount > 1 ? target.m_resolvedColorTarget : target.m_sceneTarget;
                                              return source.IsCreated() && source.GetSampleCount() == 1
                                                  ? DebugTargetSource{ &source.GetColor(), source.GetColorSrvIndex(), source.GetDesc().m_width, source.GetDesc().m_height }
                                                  : DebugTargetSource{};
                                          } });
        renderSystem.RegisterDebugTarget({ "SceneDepth", DebugTargetViewMode::Depth, [this] {
                                              ViewTarget& target = m_viewTargets[static_cast<std::size_t>(RenderViewId::Main)];
                                              RenderTarget& source = m_sampleCount > 1 ? target.m_resolvedDepthTarget : target.m_sceneTarget;
                                              const bool isFresh = m_sampleCount == 1 || target.m_isDepthResolvedThisFrame;
                                              return source.IsCreated() && source.GetSampleCount() == 1 && isFresh
                                                  ? DebugTargetSource{ &source.GetDepth(), source.GetDepthSrvIndex(), source.GetDesc().m_width, source.GetDesc().m_height }
                                                  : DebugTargetSource{};
                                          } });
#endif
        // メインの視点の的の大きさは、出力の大きさ（8c-1）
        if (!CreateTargets(RenderViewId::Main, renderSystem.GetOutputWidth(), renderSystem.GetOutputHeight())) {
            if (m_sampleCount == 1) {
                Finalize();
                return false; // 1 サンプルの場面の的を作れないのは、前と同じく起動の失敗
            }
            // 多重サンプルの的か解決の PSO を作れない（大きい窓の 8x で GPU のメモリが足りないなど）: 起動は続け、作り直せるまで効果と MSAA を飛ばす（OnResize の
            // 失敗と同じ扱い。数は下げないので、「デバッグ」の窓か settings.json で下げる）。起動を止めると、settings.json に残った数で、次の起動も止まるため
            ENGINE_LOG_WARN(std::format("the post effect scene target cannot be created with {} samples at startup; post effects and MSAA are skipped, and the scene is drawn straight to the output without the conversion to sRGB (it looks darker), until the size, the clear color or the sample count changes.", m_sampleCount));
            m_viewTargets[static_cast<std::size_t>(RenderViewId::Main)].m_hasWarnedCreateFailure = true;
        }
        return true;
    }

    void SceneTargetPass::Finalize() {
        for (ViewTarget& viewTarget : m_viewTargets) {
            ReleaseViewTargets(viewTarget.m_sceneTarget, viewTarget.m_resolvedColorTarget, viewTarget.m_resolvedDepthTarget);
            viewTarget.m_width = 0;
            viewTarget.m_height = 0;
            viewTarget.m_hasWarnedCreateFailure = false;
        }
        m_colorResolveShader.reset();
        m_depthResolveShader.reset();
        m_pipelineStates = nullptr;
        m_device = nullptr;
        m_sampleCount = 1;
        m_isPostEffectPassAvailable = false;
        m_isDepthResolveRequired = false;
    }

    void SceneTargetPass::Draw(RenderContext& context) {
        // 的と消す色は、今の視点の組（8c-2）
        const RenderViewId view = context.m_viewFrame.m_id;
        ViewTarget& viewTarget = m_viewTargets[static_cast<std::size_t>(view)];
        viewTarget.m_isDepthResolvedThisFrame = false; // このフレームの解決は、まだ（ResolveDepth が立てる）
        // 消す色が作ったときと違えば（背景の色を変えたとき）、その色を最適な消す値にして作り直す（違う色で消すと #820。ビットで比べる）。
        // 前の作り直しに失敗して的が無いときも、色が変われば作り直してみる（そのため FindActiveTarget より先に見る）。大きさは出力の大きさ（8c-1）。
        // 失敗が続くとき毎フレーム Error を出さないように、試すのは大きさか色かサンプルの数が変わったときだけ（大きさは OnResize、サンプルの数は OnMsaaSampleCountChanged）。
        // 解決の的は消さないので消す色を持たず、できていれば作り直さない（CreateResolveTargets）
        if (m_isPostEffectPassAvailable) {
            const std::array<float, 4>& clearColor = context.GetView().m_clearColor;
            if (std::memcmp(clearColor.data(), viewTarget.m_clearColor.data(), sizeof(viewTarget.m_clearColor)) != 0) {
                viewTarget.m_clearColor = clearColor;
                const bool isRecreated = CreateTargets(view, context.m_outputWidth, context.m_outputHeight);
                if (!isRecreated && !viewTarget.m_hasWarnedCreateFailure) {
                    ENGINE_LOG_WARN(std::format("the post effect scene target ({} view) cannot be recreated for the new clear color; post effects and MSAA are skipped, and the scene is drawn straight to the output without the conversion to sRGB (it looks darker), until the size, the clear color or the sample count changes.",
                        GetRenderViewName(view)));
                }
                viewTarget.m_hasWarnedCreateFailure = !isRecreated;
            }
        }
        RenderTarget* const target = FindActiveTarget(context);
        if (target == nullptr) {
            return; // 的が無い（作り直しに失敗した）なら、PostEffectPass の FindActiveTarget も nullptr を返し、場面は出力に描く
        }
        // 色を RENDER_TARGET へ（前のフレームで読んだなら PIXEL_SHADER_RESOURCE から）遷移させてから置き、消す
        context.BindTarget(*target);
        target->Clear(context.m_commandList);
    }

    void SceneTargetPass::OnResize(RenderViewId view, int width, int height) {
        if (m_device == nullptr || view >= RenderViewId::Count) {
            return;
        }
        // まだ無い組（編集用の視点の、最初の呼び出し。8c-2）も、ここで作る
        ViewTarget& viewTarget = m_viewTargets[static_cast<std::size_t>(view)];
        const bool isReady = CreateTargets(view, width, height);
        if (!isReady && !viewTarget.m_hasWarnedCreateFailure) {
            ENGINE_LOG_WARN(std::format("the post effect scene target ({} view) cannot be resized to {} x {}; post effects and MSAA are skipped, and the scene is drawn straight to the output without the conversion to sRGB (it looks darker), until the size, the clear color or the sample count changes.",
                GetRenderViewName(view), width, height));
        }
        viewTarget.m_hasWarnedCreateFailure = !isReady;
    }

    void SceneTargetPass::OnMsaaSampleCountChanged(std::uint32_t sampleCount) {
        if (m_device == nullptr) {
            return;
        }
        m_sampleCount = sampleCount;
        // 作ろうとしたことのある組（大きさを覚えている組。編集用の視点は、Scene の窓が一度でも絵を出した後）を、今の大きさで作り直す（解決の PSO も CreateTargets が作る。
        // 多重サンプルに初めてなったとき。作れなければ、その組の的も手放して、効果と MSAA を飛ばす）
        for (std::size_t index = 0; index < m_viewTargets.size(); ++index) {
            ViewTarget& viewTarget = m_viewTargets[index];
            if (viewTarget.m_width <= 0 || viewTarget.m_height <= 0) {
                continue;
            }
            const RenderViewId view = static_cast<RenderViewId>(index);
            const bool isReady = CreateTargets(view, viewTarget.m_width, viewTarget.m_height);
            if (!isReady && !viewTarget.m_hasWarnedCreateFailure) {
                ENGINE_LOG_WARN(std::format("the post effect scene target ({} view) cannot be recreated with {} sample(s); post effects and MSAA are skipped, and the scene is drawn straight to the output without the conversion to sRGB (it looks darker), until the size, the clear color or the sample count changes.",
                    GetRenderViewName(view), sampleCount));
            }
            viewTarget.m_hasWarnedCreateFailure = !isReady;
        }
    }

    RenderTarget* SceneTargetPass::FindActiveTarget(const RenderContext& context) {
        // 多重サンプルの的は、同じ組の解決の 2 つの的と一緒に作る（CreateTargets は、どれかを作れなければ組の全部を手放す）ので、描く的があれば読む側も読める
        RenderTarget& sceneTarget = m_viewTargets[static_cast<std::size_t>(context.m_viewFrame.m_id)].m_sceneTarget;
        const RenderTargetDesc& desc = sceneTarget.GetDesc();
        const bool isActive = m_isPostEffectPassAvailable && sceneTarget.IsCreated() &&
            desc.m_width == static_cast<std::uint32_t>(context.m_outputWidth) && desc.m_height == static_cast<std::uint32_t>(context.m_outputHeight);
        return isActive ? &sceneTarget : nullptr;
    }

    RenderTarget& SceneTargetPass::ResolveColor(RenderContext& context, RenderTarget& activeTarget) {
        if (activeTarget.GetSampleCount() == 1) {
            return activeTarget;
        }
        // 解決の的は、今の視点の組の物（8c-2。activeTarget も、同じ視点の FindActiveTarget が返した物）
        ViewTarget& viewTarget = m_viewTargets[static_cast<std::size_t>(context.m_viewFrame.m_id)];
        ENGINE_ASSERT(&activeTarget == &viewTarget.m_sceneTarget, "SceneTargetPass::ResolveColor must be given the active target of the same view.");
        // 多重サンプルの色を読む状態へ（BindTarget が、解決の的の RENDER_TARGET への遷移と一緒に、1 回の ResourceBarrier で出す）。全部の画素を描き直すので、消さない
        const ResolveSectionScope section(context, L"MsaaResolve");
        context.m_stateTracker.Transition(activeTarget.GetColor(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindTarget(viewTarget.m_resolvedColorTarget);
        DrawResolve(context, *m_pipelineStates, *m_colorResolveShader, DepthStencilStateType::ReadOnly, activeTarget.GetColorSrvIndex());
        return viewTarget.m_resolvedColorTarget;
    }

    RenderTarget& SceneTargetPass::ResolveDepth(RenderContext& context, RenderTarget& activeTarget) {
        if (activeTarget.GetSampleCount() == 1) {
            return activeTarget;
        }
        ViewTarget& viewTarget = m_viewTargets[static_cast<std::size_t>(context.m_viewFrame.m_id)];
        ENGINE_ASSERT(&activeTarget == &viewTarget.m_sceneTarget, "SceneTargetPass::ResolveDepth must be given the active target of the same view.");
        // 深度の解決の的は、多重サンプルならどの GPU でも作る（9e2w の a②。作り直しに失敗したフレームは、FindActiveTarget が的を返さないので、ここへ来ない）
        ENGINE_ASSERT(viewTarget.m_resolvedDepthTarget.IsCreated(), "SceneTargetPass::ResolveDepth needs the depth resolve target.");
        if (!viewTarget.m_resolvedDepthTarget.IsCreated()) {
            return activeTarget;
        }
        // このフレームに解決してあれば、もう写さない（読むパスが複数あっても 1 回。深度を書くパスより後で呼ぶ決まり）
        if (viewTarget.m_isDepthResolvedThisFrame) {
            return viewTarget.m_resolvedDepthTarget;
        }
        // 多重サンプルの深度を読む状態へ遷移させ、深度だけの的を置いて 1 で消し、LESS_EQUAL で比べて書く PSO でサンプル 0 を写す（深度は 0〜1 なので、全部の画素が通る）
        const ResolveSectionScope section(context, L"MsaaDepthResolve");
        context.m_stateTracker.Transition(activeTarget.GetDepth(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindTarget(viewTarget.m_resolvedDepthTarget);
        viewTarget.m_resolvedDepthTarget.Clear(context.m_commandList);
        DrawResolve(context, *m_pipelineStates, *m_depthResolveShader, DepthStencilStateType::ReadWrite, activeTarget.GetDepthSrvIndex());
        viewTarget.m_isDepthResolvedThisFrame = true;
        return viewTarget.m_resolvedDepthTarget;
    }

    bool SceneTargetPass::CreateTargets(RenderViewId view, int width, int height) {
        const std::size_t index = static_cast<std::size_t>(view);
        ViewTarget& viewTarget = m_viewTargets[index];
        viewTarget.m_width = width;
        viewTarget.m_height = height;
        // 描く的は、大きさのほかに消す色とサンプルの数も変わるので、いつも Create で作る（前の資源と枡は遅延で手放す。大きさが範囲の外か、GPU がその数を扱えなければ、
        // RenderTarget が Error を出す）
        const bool isReady = viewTarget.m_sceneTarget.Create(*m_device, MakeSceneTargetDesc(width, height, viewTarget.m_clearColor, m_sampleCount), kSceneTargetNames[index]) &&
            CreateResolveTargets(view, width, height) && CreateResolvePipelineStates(view);
        if (!isReady) {
            // どれかを作れなければ、その組の全部を手放す（描く的だけが残ると、読む側が読めない絵を描く。解決の PSO が無いと、解決の的が描かれないまま読まれる。
            // FindActiveTarget は、描く的が無ければ切り替えない）
            ReleaseViewTargets(viewTarget.m_sceneTarget, viewTarget.m_resolvedColorTarget, viewTarget.m_resolvedDepthTarget);
        }
        return isReady;
    }

    bool SceneTargetPass::CreateResolveTargets(RenderViewId view, int width, int height) {
        const std::size_t index = static_cast<std::size_t>(view);
        ViewTarget& viewTarget = m_viewTargets[index];
        if (m_sampleCount == 1) {
            // 1 サンプルでは解決しない（読む側は描く的をそのまま読む）
            viewTarget.m_resolvedColorTarget.Destroy();
            viewTarget.m_resolvedDepthTarget.Destroy();
            return true;
        }
        // 形式は変わらないので、作ってあれば大きさだけを変える（同じ大きさなら何もしない。消す色だけが変わったときは作り直さない）。前の作り直しに失敗した的は、
        // 形式を忘れているので Create で作る（RenderTarget::Resize の決まり）
        const std::uint32_t targetWidth = static_cast<std::uint32_t>(width);
        const std::uint32_t targetHeight = static_cast<std::uint32_t>(height);
        const bool isColorReady = viewTarget.m_resolvedColorTarget.IsCreated()
            ? viewTarget.m_resolvedColorTarget.Resize(*m_device, targetWidth, targetHeight)
            : viewTarget.m_resolvedColorTarget.Create(*m_device, { targetWidth, targetHeight, RenderTargetColorFormat::Rgba16Float, RenderTargetDepthFormat::None }, kResolveTargetNames[index]);
        // 深度の解決の的は、遮蔽（AO）と体積の火が読む。AO を使えない GPU（RayQuery が無い）では、火が頼んだときだけ作る（FW12-GPU-008。AmbientOcclusionPass は、その GPU では
        // 的を作らず描かない。火は RequireDepthResolveTarget で頼む。E1）
        if (!m_device->IsRayQuerySupported() && !m_isDepthResolveRequired) {
            viewTarget.m_resolvedDepthTarget.Destroy();
            return isColorReady;
        }
        const bool isDepthReady = viewTarget.m_resolvedDepthTarget.IsCreated()
            ? viewTarget.m_resolvedDepthTarget.Resize(*m_device, targetWidth, targetHeight)
            : viewTarget.m_resolvedDepthTarget.Create(*m_device, { targetWidth, targetHeight, RenderTargetColorFormat::None, RenderTargetDepthFormat::Depth24Stencil8 }, kResolveTargetNames[index]);
        return isColorReady && isDepthReady;
    }

    void SceneTargetPass::RequireDepthResolveTarget() {
        if (m_isDepthResolveRequired || m_device == nullptr) {
            return;
        }
        m_isDepthResolveRequired = true;
        if (m_sampleCount == 1) {
            return; // 1 サンプルでは解決しない（多重サンプルに切り替えたときに、CreateResolveTargets が作る）
        }
        for (std::size_t index = 0; index < m_viewTargets.size(); ++index) {
            ViewTarget& viewTarget = m_viewTargets[index];
            if (viewTarget.m_width <= 0 || viewTarget.m_resolvedDepthTarget.IsCreated() || !viewTarget.m_sceneTarget.IsCreated()) {
                continue; // まだ作っていない組（作るときに足す）か、もうある
            }
            const auto view = static_cast<RenderViewId>(index);
            if (!CreateResolveTargets(view, viewTarget.m_width, viewTarget.m_height) || !CreateResolvePipelineStates(view)) {
                viewTarget.m_resolvedDepthTarget.Destroy();
                ENGINE_LOG_WARN(std::format("the depth resolve target ({} view) cannot be created; the fire volume is not cut by the scene depth in that view.", GetRenderViewName(view)));
            }
        }
    }

    bool SceneTargetPass::CanResolveDepth(const RenderContext& context, const RenderTarget& activeTarget) const {
        if (activeTarget.GetSampleCount() == 1) {
            return true;
        }
        return m_viewTargets[static_cast<std::size_t>(context.m_viewFrame.m_id)].m_resolvedDepthTarget.IsCreated();
    }

    bool SceneTargetPass::CreateResolvePipelineStates(RenderViewId view) {
        if (m_sampleCount == 1) {
            return true; // 解決しない（多重サンプルに切り替えたときに作る）
        }
        // 解決の PSO を、解決の的の形式で作っておく（最初のフレームの遅れを避ける。どの視点の組も形式は同じなので、2 つ目の組では表から引くだけ。Draw の鍵は今の描く先から
        // 取る。Error は PipelineStateCache が出す）。深度の解決の PSO は、深度の解決の的があるときに作る
        const ViewTarget& viewTarget = m_viewTargets[static_cast<std::size_t>(view)];
        const bool isColorReady = m_pipelineStates->FindOrCreate(MakeResolvePipelineStateKey(*m_colorResolveShader, DepthStencilStateType::ReadOnly,
                                      viewTarget.m_resolvedColorTarget.GetColorFormat(), viewTarget.m_resolvedColorTarget.GetDepthFormat())) != nullptr;
        const bool isDepthReady = !viewTarget.m_resolvedDepthTarget.IsCreated() ||
            m_pipelineStates->FindOrCreate(MakeResolvePipelineStateKey(*m_depthResolveShader, DepthStencilStateType::ReadWrite, viewTarget.m_resolvedDepthTarget.GetColorFormat(),
                viewTarget.m_resolvedDepthTarget.GetDepthFormat())) != nullptr;
        return isColorReady && isDepthReady;
    }
} // namespace Engine
