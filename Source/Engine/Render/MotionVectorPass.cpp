#include "Engine/Render/MotionVectorPass.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

#include "Engine/Graphics/GpuMarkerScope.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Render/FrustumCulling.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/SceneTargetPass.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// 途中の的の一覧の行の名前（Debug の窓に出す。的の資源の名前と同じ）
        constexpr const char* kDebugTargetName = "MotionVectors";
        /// 全画面の三角形の頂点の数（FullScreenVS が SV_VertexID から作る）
        constexpr std::uint32_t kFullScreenVertexCount = 3;

        /// @brief 2 段目で描き直す物か（前の world があり、今の world と違う、スキンでない物）。
        [[nodiscard]] bool IsMovingRigidItem(const RenderItem& item) {
            return item.m_hasPreviousWorld && item.m_skinRows.empty() && item.m_previousWorld != item.m_world;
        }
    } // namespace

    MotionVectorPass::~MotionVectorPass() { Finalize(); }

    bool MotionVectorPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_pipelineStates != nullptr) {
            return true;
        }
        m_cameraShader = renderSystem.GetStandardShader(StandardShader::MotionVectorCamera);
        m_objectShader = renderSystem.GetStandardShader(StandardShader::MotionVectorObject);
        if (m_cameraShader == nullptr || m_objectShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard MotionVector shaders are not loaded.");
            Finalize();
            return false;
        }
        m_device = &device;
        m_renderSystem = &renderSystem;
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
#if ENGINE_DEBUG_TOOLS
        // 途中の的の窓に、メインの視点の速度の的を出す（向きを色で見る。値は UV の差でとても小さいので、表示の露出に 20 を掛ける）。この行を選ぶと、速度の的を描き始める
        DebugTargetEntry entry{ kDebugTargetName, DebugTargetViewMode::MotionVector, [this] {
                                   RenderTarget& target = m_velocityTarget;
                                   return target.IsCreated() ? DebugTargetSource{ &target.GetColor(), target.GetColorSrvIndex(), target.GetDesc().m_width, target.GetDesc().m_height }
                                                             : DebugTargetSource{};
                               } };
        entry.m_exposureScale = 20.0f;
        renderSystem.RegisterDebugTarget(std::move(entry));
#endif
        return true;
    }

    void MotionVectorPass::Finalize() {
        m_velocityTarget.Destroy();
        m_objectShader.reset();
        m_cameraShader.reset();
        m_pipelineStates = nullptr;
        m_renderSystem = nullptr;
        m_device = nullptr;
        m_debugTargetIndex = -1;
        m_isRequested = false;
    }

    bool MotionVectorPass::IsVelocityRequested() const {
#if ENGINE_DEBUG_TOOLS
        if (m_debugTargetIndex < 0) {
            return false;
        }
        return m_renderSystem->GetDebugTargetViewRequest(DebugTargetViewChannel::Panel).m_index == m_debugTargetIndex ||
            m_renderSystem->GetDebugTargetViewRequest(DebugTargetViewChannel::GameView).m_index == m_debugTargetIndex;
#else
        return false; // t1 では Debug の窓だけが頼む（t2 で TAA の欄を足す）
#endif
    }

    void MotionVectorPass::PrepareFrame([[maybe_unused]] const RenderFrame& frame) {
        m_isRequested = false;
        if (m_renderSystem == nullptr || m_sceneTargetPass == nullptr) {
            return;
        }
#if ENGINE_DEBUG_TOOLS
        // 行の番号は、全部のパスが Initialize で登録し終えてから引く（一覧は Finalize まで足すだけなので、引けた番号は変わらない）
        if (m_debugTargetIndex < 0) {
            const std::span<const DebugTargetEntry> targets = m_renderSystem->GetDebugTargets();
            for (std::size_t index = 0; index < targets.size(); ++index) {
                if (targets[index].m_name == kDebugTargetName) {
                    m_debugTargetIndex = static_cast<int>(index);
                    break;
                }
            }
        }
#endif
        if (!IsVelocityRequested()) {
            return;
        }
        const int width = m_renderSystem->GetOutputWidth();
        const int height = m_renderSystem->GetOutputHeight();
        if (width <= 0 || height <= 0) {
            return;
        }
        // 速度の的は、要るフレームが来てから作る（作れなければ、このフレームは描かない。Error は RenderTarget が出す）
        if (!m_velocityTarget.IsCreated()) {
            RenderTargetDesc desc{};
            desc.m_width = static_cast<std::uint32_t>(width);
            desc.m_height = static_cast<std::uint32_t>(height);
            desc.m_colorFormat = RenderTargetColorFormat::Rg16Float;
            desc.m_depthFormat = RenderTargetDepthFormat::None;
            if (!m_velocityTarget.Create(*m_device, desc, L"MotionVectors")) {
                return;
            }
        }
        else if (!m_velocityTarget.Resize(*m_device, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height))) {
            return;
        }
        m_sceneTargetPass->RequireDepthResolveTarget();
        m_renderSystem->RequestPreviousWorldTable(); // 前の world の列は、次の Draw で RenderSystem が物の表と一緒に書く
        m_isRequested = true;
    }

    void MotionVectorPass::OnResize(RenderViewId view, int width, int height) {
        if (view != RenderViewId::Main || !m_velocityTarget.IsCreated() || width <= 0 || height <= 0 || m_device == nullptr) {
            return;
        }
        static_cast<void>(m_velocityTarget.Resize(*m_device, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height))); // 失敗は Error。次の PrepareFrame が作り直す
    }

    void MotionVectorPass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_pipelineStates != nullptr, "MotionVectorPass is not initialized.");
        if (!m_isRequested || context.m_viewFrame.m_id != RenderViewId::Main || !m_velocityTarget.IsCreated()) {
            return;
        }
        if (static_cast<int>(m_velocityTarget.GetDesc().m_width) != context.m_outputWidth || static_cast<int>(m_velocityTarget.GetDesc().m_height) != context.m_outputHeight) {
            return; // 大きさが変わった途中のフレーム（次の PrepareFrame が合わせる）
        }
        RenderTarget* const sceneTarget = m_sceneTargetPass->FindActiveTarget(context);
        if (sceneTarget == nullptr || !m_sceneTargetPass->CanResolveDepth(context, *sceneTarget)) {
            return;
        }
        // 定数はリングに書かない（前のフレームの値は FrameCB、前の world は RenderSystem が書いた列から読む。FW12-GPU-004）
        const GpuMarkerScope marker(context.m_device, context.m_commandList, L"MotionVectors");
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        // 1. 場面の 1 サンプルの深度（多重サンプルなら解決した物。解決は描く先を深度の的に変える）を PS で読む状態へ。速度の的を描く先に置いて 0 で消す
        RenderTarget& depthSource = m_sceneTargetPass->ResolveDepth(context, *sceneTarget);
        context.m_stateTracker.Transition(depthSource.GetDepth(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindTarget(m_velocityTarget);
        m_velocityTarget.Clear(commandList);
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, depthSource.GetDepthSrvIndex(), kPostEffectSourceTextureSlot);

        // 2. カメラの動きだけの速度（全画面の三角形）
        PipelineStateKey key{};
        key.m_shader = m_cameraShader.get();
        key.m_shaderVersion = m_cameraShader->GetVersion();
        key.m_rasterizer = RasterizerStateType::CullNone;
        key.m_depthStencil = DepthStencilStateType::Disabled;
        key.m_blend = BlendStateType::Opaque;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = DXGI_FORMAT_UNKNOWN;
        key.m_sampleCount = 1;
        if (ID3D12PipelineState* const cameraPipelineState = m_pipelineStates->FindOrCreate(key); cameraPipelineState != nullptr) {
            commandList->SetPipelineState(cameraPipelineState);
            commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            commandList->DrawInstanced(kFullScreenVertexCount, 1, 0, 0);
            // 3. 動いた剛体の速度を上に書く（前の world の列を書けたフレームだけ）
            if (m_renderSystem->IsPreviousWorldTableWritten()) {
                DrawMovingObjects(context);
            }
        }

        // 4. 速度の的を読む状態へ（途中の的の窓と t2 の TAA が読む）。場面の的を描く先に戻す（深度は DEPTH_WRITE へ。後の SkyPass がそのまま描く）
        context.m_stateTracker.Transition(m_velocityTarget.GetColor(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindTarget(*sceneTarget);
    }

    void MotionVectorPass::DrawMovingObjects(RenderContext& context) {
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        PipelineStateKey key{};
        key.m_shader = m_objectShader.get();
        key.m_shaderVersion = m_objectShader->GetVersion();
        key.m_rasterizer = RasterizerStateType::CullBack;
        key.m_depthStencil = DepthStencilStateType::Disabled;
        key.m_blend = BlendStateType::Opaque;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = DXGI_FORMAT_UNKNOWN;
        key.m_sampleCount = 1;
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
        if (pipelineState == nullptr) {
            return; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）
        }
        commandList->SetPipelineState(pipelineState);
        const std::span<const std::uint8_t> visible = context.m_viewFrame.m_visibleObjects;
        const Mesh* boundMesh = nullptr;
        for (const RenderItem& item : context.m_frame.m_queue.GetOpaqueItems()) {
            if (!IsMovingRigidItem(item) || !IsObjectVisible(visible, item.m_objectIndex)) {
                continue;
            }
            const SubMesh& subMesh = item.m_mesh->GetSubMeshes()[item.m_subMeshIndex];
            if (subMesh.m_indexCount == 0) {
                continue;
            }
            if (!context.BindObject(item.m_objectIndex)) {
                return; // 物の表が無いフレーム（ふつうは IsPreviousWorldTableWritten が false で、ここに来ない）
            }
            if (item.m_mesh != boundMesh) {
                item.m_mesh->Bind(commandList);
                boundMesh = item.m_mesh;
            }
            commandList->DrawIndexedInstanced(subMesh.m_indexCount, 1, subMesh.m_startIndex, 0, 0);
        }
    }
} // namespace Engine
