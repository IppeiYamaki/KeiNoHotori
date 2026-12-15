#include "Engine/Render/DebugTargetViewPass.h"

#if ENGINE_DEBUG_TOOLS
#include <algorithm>
#include <cstdint>
#include <format>
#include <span>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/DebugTargetView.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 全画面の三角形の頂点の数（FullScreenVS が SV_VertexID 0〜2 から作る）。
        constexpr UINT kFullScreenVertexCount = 3;

        // MaterialCB の g_custom に書く表示の方式は、DebugTargetViewPS.hlsl の DEBUG_TARGET_VIEW_* と同じ番号
        static_assert(static_cast<int>(DebugTargetViewMode::LinearColor) == 0 && static_cast<int>(DebugTargetViewMode::DisplayColor) == 1 &&
                static_cast<int>(DebugTargetViewMode::Depth) == 2 && static_cast<int>(DebugTargetViewMode::SingleChannel) == 3 &&
                static_cast<int>(DebugTargetViewMode::MotionVector) == 4,
            "DebugTargetViewMode must match DEBUG_TARGET_VIEW_* in DebugTargetViewPS.hlsl.");
        // g_custom に書く SRV の形は、DebugTargetViewPS.hlsl の DEBUG_TARGET_SHAPE_* と同じ番号
        static_assert(static_cast<int>(DebugTargetShape::Texture2D) == 0 && static_cast<int>(DebugTargetShape::CubeFaces) == 1,
            "DebugTargetShape must match DEBUG_TARGET_SHAPE_* in DebugTargetViewPS.hlsl.");
    } // namespace

    DebugTargetViewPass::~DebugTargetViewPass() { Finalize(); }

    bool DebugTargetViewPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        m_shader = renderSystem.GetStandardShader(StandardShader::DebugTargetView);
        if (m_shader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard DebugTargetView shader is not loaded.");
            return false;
        }
        m_device = &device;
        m_renderSystem = &renderSystem;
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        return true;
    }

    void DebugTargetViewPass::Finalize() {
        if (m_renderSystem != nullptr) {
            m_renderSystem->SetDebugTargetViewImage(nullptr, DebugTargetViewChannel::Panel);
            m_renderSystem->SetDebugTargetViewImage(nullptr, DebugTargetViewChannel::GameView);
        }
        for (RenderTarget& image : m_images) {
            image.Destroy();
        }
        m_shader.reset();
        m_hasWarnedRingFull = false;
        m_hasWarnedMultisampleSource = false;
        m_pipelineStates = nullptr;
        m_renderSystem = nullptr;
        m_device = nullptr;
    }

    void DebugTargetViewPass::Draw(RenderContext& context) {
        DrawChannel(context, DebugTargetViewChannel::Panel);
        DrawChannel(context, DebugTargetViewChannel::GameView);
    }

    void DebugTargetViewPass::DrawChannel(RenderContext& context, DebugTargetViewChannel channel) {
        const DebugTargetViewRequest& request = m_renderSystem->GetDebugTargetViewRequest(channel);
        const std::span<const DebugTargetEntry> entries = m_renderSystem->GetDebugTargets();
        if (request.m_index < 0 || static_cast<std::size_t>(request.m_index) >= entries.size()) {
            return; // 窓を閉じているか、選んでいない
        }
        const DebugTargetEntry& entry = entries[static_cast<std::size_t>(request.m_index)];
        const DebugTargetSource source = entry.m_find != nullptr ? entry.m_find() : DebugTargetSource{};
        if (source.m_resource == nullptr || source.m_resource->m_resource == nullptr || source.m_width == 0 || source.m_height == 0) {
            return; // このフレームは読めない（的が無い、多重サンプルで解決していない、など）
        }
        // 多重サンプルの資源は Texture2D として読めない（FW12-GPU-012。Game が登録した読み先の誤りも、写さずに 1 回だけ知らせる）
        if (source.m_resource->m_resource->GetDesc().SampleDesc.Count != 1) {
            if (!m_hasWarnedMultisampleSource) {
                ENGINE_LOG_WARN(std::format("The debug target '{}' is multisampled; register the resolved single-sample target instead. It is not shown.", entry.m_name));
                m_hasWarnedMultisampleSource = true;
            }
            return;
        }
        // b2 の 1 枠を切り出す前に、区画の残りを数える（直前の DebugLinePass が使える分を使い切ることがある。FW12-GPU-004）
        if (context.GetUsableRingBytes(UploadRing::kDefaultAlignment) < UploadRing::kDefaultAlignment) {
            if (!m_hasWarnedRingFull) {
                ENGINE_LOG_WARN("The upload ring is nearly full; the debug target view is skipped for the frames that have no room for its constants.");
                m_hasWarnedRingFull = true;
            }
            return;
        }
        // 表示用の的の大きさ（途中の的の窓は ComputeDebugTargetDisplaySize、Game の窓は頼みの枠に比を保って収める）
        const DebugTargetDisplaySize size = channel == DebugTargetViewChannel::GameView
            ? ComputeDebugTargetFitSize(source.m_width, source.m_height, request.m_fitWidth, request.m_fitHeight)
            : ComputeDebugTargetDisplaySize(source.m_width, source.m_height);
        if (size.m_width == 0 || size.m_height == 0) {
            return; // Game の窓の枠が 0（窓が見えない）
        }
        RenderTarget& image = m_images[static_cast<std::size_t>(channel)];
        if (!PrepareImage(image, size)) {
            return; // Error は RenderTarget が出す
        }
        // 表示の値（g_custom。並びは DebugTargetViewPS.hlsl の頭）。射影行列の _33 と _43 は、深度を距離に直すのに使う（メインの視点の物）。面とミップは、窓が前の行の
        // 値のまま頼みを入れても外を読まないように、行の数に収める（TEXTURE2D の行の面は 0。PS も SRV の数で収める。9e1c の c②）
        MaterialCB constants{};
        const Matrix& projection = context.GetView().m_projection;
        const std::uint32_t mipCount = std::max(entry.m_mipCount, 1u);
        const int mipLevel = std::clamp(request.m_mipLevel, 0, static_cast<int>(mipCount) - 1);
        const int cubeFace = entry.m_shape == DebugTargetShape::CubeFaces ? std::clamp(request.m_cubeFace, 0, static_cast<int>(kDebugTargetCubeFaceCount) - 1) : 0;
        constants.g_custom[0] = Vector4(static_cast<float>(entry.m_mode), request.m_exposure * entry.m_exposureScale, request.m_depthRange, 0.0f);
        constants.g_custom[1] = Vector4(projection.Get(2, 2), projection.Get(3, 2), 0.0f, 0.0f);
        constants.g_custom[2] = Vector4(static_cast<float>(entry.m_shape), static_cast<float>(cubeFace), static_cast<float>(mipLevel), 0.0f);
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        if (!m_constants.WriteAndBind(context.m_device.GetUploadRing(), commandList, kRootParameterMaterialCB, constants)) {
            return; // リングが溢れた（Error は UploadRing が出す）
        }
        // 読む的を読む状態へ（BindTarget が、表示用の的の RENDER_TARGET への遷移と一緒に出す）
        context.m_stateTracker.Transition(*source.m_resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindTarget(image);
        PipelineStateKey key{};
        key.m_shader = m_shader.get();
        key.m_shaderVersion = m_shader->GetVersion();
        key.m_rasterizer = RasterizerStateType::CullBack;
        key.m_depthStencil = DepthStencilStateType::ReadOnly;
        key.m_blend = BlendStateType::Opaque;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
        if (pipelineState != nullptr) {
            commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, source.m_srvIndex, kPostEffectSourceTextureSlot);
            commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            commandList->SetPipelineState(pipelineState);
            commandList->DrawInstanced(kFullScreenVertexCount, 1, 0, 0);
        }
        // 表示用の的を ImGui が読む状態にし、描く先を出力へ戻す（BindBackBuffer が、ためた遷移と一緒に出す）
        context.m_stateTracker.Transition(image.GetColor(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindBackBuffer();
        if (pipelineState != nullptr) {
            m_renderSystem->SetDebugTargetViewImage(&image, channel, request.m_index);
        }
    }

    bool DebugTargetViewPass::PrepareImage(RenderTarget& image, const DebugTargetDisplaySize& size) {
        // 大きさは呼ぶ側が、読む的のミップ 0 の大きさから決める（キューブの面やミップを替えても変わらないので、作り直さない）
        if (image.IsCreated() && image.GetDesc().m_width == size.m_width && image.GetDesc().m_height == size.m_height) {
            return true;
        }
        // 大きさが変わったら作り直す（前の資源と枡は遅延で手放す。窓は前のフレームの絵を ImGui に渡しているが、GPU が読み終わるまで遅延解放が守る）
        RenderTargetDesc desc{ size.m_width, size.m_height, RenderTargetColorFormat::Rgba8Unorm, RenderTargetDepthFormat::None };
        desc.m_hasDisplayView = true;
        if (!image.Create(*m_device, desc, &image == &m_images[static_cast<std::size_t>(DebugTargetViewChannel::GameView)] ? L"DebugTargetViewGame" : L"DebugTargetView")) {
            return false; // Error は RenderTarget が出す
        }
        return true;
    }
} // namespace Engine
#endif
