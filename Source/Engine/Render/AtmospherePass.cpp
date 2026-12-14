#include "Engine/Render/AtmospherePass.h"

#include <d3d12.h>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Render/AtmosphereTables.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/SceneTargetPass.h"
#include "Engine/Render/SkyPass.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        constexpr UINT kFullScreenVertexCount = 3; ///< 全画面の三角形の頂点の数（FullScreenVS が SV_VertexID 0〜2 から作る）
    } // namespace

    AtmospherePass::AtmospherePass(SceneTargetPass& sceneTargetPass) : m_sceneTargetPass(&sceneTargetPass) {}

    AtmospherePass::~AtmospherePass() { Finalize(); }

    bool AtmospherePass::Initialize([[maybe_unused]] GraphicsDevice& device, RenderSystem& renderSystem) {
        m_shader = renderSystem.GetStandardShader(StandardShader::AtmosphereHaze);
        m_multisampleShader = renderSystem.GetStandardShader(StandardShader::AtmosphereHazeMs);
        if (m_shader == nullptr || m_multisampleShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard atmosphere haze shader is not loaded.");
            Finalize();
            return false;
        }
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_atmosphereTables = &renderSystem.GetAtmosphereTables();
        return true;
    }

    void AtmospherePass::Finalize() {
        m_pipelineStates = nullptr;
        m_atmosphereTables = nullptr;
        m_multisampleShader.reset();
        m_shader.reset();
    }

    void AtmospherePass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_shader != nullptr && m_multisampleShader != nullptr, "AtmospherePass is not initialized.");
        const RenderView& view = context.GetView();
        // 霞も霧も掛けないフレーム（空が off、表がまだ無い、倍率が 0 で、霧が無い）と編集用の視点は、D3D12 を 1 回も呼ばない（追加の問 12）。
        // 霧（天気の見た目の w3）は、霞が off でも、このパスの同じ三角形で掛ける
        if (context.m_viewFrame.m_id != RenderViewId::Main || (!m_atmosphereTables->IsHazeActive(view.m_sky) && !context.m_frame.m_fog.IsActive())) {
            return;
        }
        RenderTarget* const sceneTarget = m_sceneTargetPass->FindActiveTarget(context);
        if (sceneTarget == nullptr) {
            return; // 場面の的が無い（作り直しに失敗した）フレームは、場面を出力に描いていて、深度を読めない
        }
        // パスの並びの誤り（場面の物を描くパスの後、透明の物の前）を見つける: 今の描く先は場面の的のはず
        ENGINE_ASSERT(context.m_target == sceneTarget, "AtmospherePass must be drawn onto the scene target (register it after OutlinePass and before TransparentPass).");
        SkyCB constants{};
        if (!TryMakeSkyInverseViewProjection(view, constants.g_skyInverseViewProjection)) {
            return; // 投影の逆行列が作れないカメラでは掛けない（空と同じ）
        }
        // PSO を先に取る（作れない鍵のフレームは、何も記録せずに戻る）。深度は置かず（色だけを描く先に置く）、比べない
        PipelineStateKey key{};
        // 多重サンプルの場面は、深度のサンプル 0 を直に読むシェーダー（深度の解決の写しを省く。追加の問 15）
        const Shader& shader = sceneTarget->GetSampleCount() > 1 ? *m_multisampleShader : *m_shader;
        key.m_shader = &shader;
        key.m_shaderVersion = shader.GetVersion();
        key.m_rasterizer = RasterizerStateType::CullBack; // 全画面の三角形は画面の上で時計回り（表）
        key.m_depthStencil = DepthStencilStateType::Disabled;
        key.m_blend = BlendStateType::DualSourceTransmittance;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = sceneTarget->GetColorFormat();
        key.m_depthFormat = DXGI_FORMAT_UNKNOWN;
        key.m_sampleCount = sceneTarget->GetSampleCount();
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
        if (pipelineState == nullptr) {
            return; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）
        }
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        // 1・2. 深度は場面の的のまま読む。ビューの回転と投影の逆（b7）
        if (!m_constants.WriteAndBind(context.m_device.GetUploadRing(), commandList, kRootParameterSkyCB, constants)) {
            context.BindTarget(*sceneTarget);
            return; // リングが溢れた（Error は UploadRing が出す）。このフレームは霞を掛けない
        }
        // 3. 深度を読む状態へ遷移させ、場面の的の色だけを描く先に置いて（遷移はここで 1 回で出す）、2 つの出力で混ぜる全画面の三角形を描く
        context.m_stateTracker.Transition(sceneTarget->GetDepth(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindTargetColorOnly(*sceneTarget);
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, sceneTarget->GetDepthSrvIndex(), kPostEffectSourceTextureSlot);
        commandList->SetPipelineState(pipelineState);
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        commandList->DrawInstanced(kFullScreenVertexCount, 1, 0, 0);
        // 4. 場面の的を深度ごと置き直す（深度は DEPTH_WRITE に戻る。後の透明の物が深度を比べる）
        context.BindTarget(*sceneTarget);
    }
} // namespace Engine
