#include "Engine/Render/EditorSelectionOutlinePass.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/EditorPicking.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    namespace {
        /// @brief 区画の終わりに残す大きさ（定数の 1 枠。ParticlePass と同じ）。
        constexpr std::uint64_t kReservedTailBytes = UploadRing::kDefaultAlignment;

        /// @brief 印の的に描く値（0 は何も無い）。
        constexpr std::uint32_t kMaskValue = 1;

        /// @brief 縁の色（見た目の値。Unity の選んだ物の縁に近いオレンジ。A は混ぜる割合）。
        constexpr Vector4 kOutlineColor(1.0f, 0.4f, 0.0f, 1.0f);

        /// @brief 全画面の三角形の頂点の数（FullScreenVS）。
        constexpr std::uint32_t kFullScreenVertexCount = 3;
    } // namespace

    EditorSelectionOutlinePass::EditorSelectionOutlinePass(const EditorPicking& picking)
        : m_picking(&picking) {}

    EditorSelectionOutlinePass::~EditorSelectionOutlinePass() { Finalize(); }

    bool EditorSelectionOutlinePass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_renderSystem != nullptr) {
            return true;
        }
        m_outlineShader = renderSystem.GetStandardShader(StandardShader::EditorSelectionOutline);
        if (m_outlineShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard EditorSelectionOutline shader is not loaded.");
            Finalize();
            return false;
        }
        if (!m_drawer.Initialize(renderSystem)) {
            Finalize();
            return false; // Error は描く部品が出す
        }
        m_device = &device;
        m_renderSystem = &renderSystem;
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_hasWarnedTargetFailure = false;
        m_hasWarnedRingShortage = false;
        return true;
    }

    void EditorSelectionOutlinePass::Finalize() {
        m_mask.Destroy();
        m_drawer.Finalize();
        m_outlineShader.reset();
        m_pipelineStates = nullptr;
        m_renderSystem = nullptr;
        m_device = nullptr;
    }

    void EditorSelectionOutlinePass::OnResize(RenderViewId view, int width, int height) {
        if (view != RenderViewId::Editor) {
            return;
        }
        m_width = width;
        m_height = height;
        if (m_mask.IsCreated() && !m_mask.Resize(*m_device, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height))) {
            m_mask.Destroy();
        }
    }

    bool EditorSelectionOutlinePass::EnsureMask() {
        if (m_mask.IsCreated()) {
            return true;
        }
        if (m_width <= 0 || m_height <= 0) {
            return false;
        }
        RenderTargetDesc desc;
        desc.m_width = static_cast<std::uint32_t>(m_width);
        desc.m_height = static_cast<std::uint32_t>(m_height);
        desc.m_colorFormat = RenderTargetColorFormat::R32Uint;
        desc.m_depthFormat = RenderTargetDepthFormat::None;
        if (!m_mask.Create(*m_device, desc, L"EditorSelectionMask")) {
            if (!m_hasWarnedTargetFailure) {
                ENGINE_LOG_WARN(std::format("The Scene view selection mask ({}x{}) could not be created; the selection outline is not drawn.", m_width, m_height));
                m_hasWarnedTargetFailure = true;
            }
            return false;
        }
        return true;
    }

    bool EditorSelectionOutlinePass::IsHighlighted(const RenderItem& item) const {
        if (!item.m_pickOwner.HasOwner()) {
            return false;
        }
        const std::span<const EditorPickOwner> owners = m_picking->GetHighlightOwners();
        return std::ranges::find(owners, item.m_pickOwner) != owners.end();
    }

    void EditorSelectionOutlinePass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_renderSystem != nullptr, "EditorSelectionOutlinePass is not initialized.");
        // 編集用の視点で、縁を付ける物があるフレームだけ描く
        if (context.m_viewFrame.m_id != RenderViewId::Editor || m_picking->GetHighlightOwners().empty()) {
            return;
        }
        const RenderQueue& queue = context.m_frame.m_queue;
        const std::span<const RenderItem> itemLists[] = { queue.GetOpaqueItems(), queue.GetTransparentItems() };
        // 縁を付ける要求と、リングから切り出す大きさ（印の分と、縁を塗る全画面の三角形の定数の 1 枠と、後の物の枠）
        std::uint64_t neededBytes = kReservedTailBytes + UploadRing::kDefaultAlignment + EditorPickItemDrawer::EstimatePassRingBytes();
        bool hasHighlightedItem = false;
        const RenderItem* previousItem = nullptr;
        for (const std::span<const RenderItem> items : itemLists) {
            for (const RenderItem& item : items) {
                if (IsHighlighted(item)) {
                    neededBytes += EditorPickItemDrawer::EstimateRingBytes(item, previousItem);
                    previousItem = &item;
                    hasHighlightedItem = true;
                }
            }
        }
        if (!hasHighlightedItem || !EnsureMask()) {
            return; // 選んだ物とその子孫のどれにも形が無い（光、カメラ、形の無い子だけの空の GameObject など）か、印の的が無い
        }
        if (context.GetUsableRingBytes(UploadRing::kDefaultAlignment) < neededBytes) {
            if (!m_hasWarnedRingShortage) {
                ENGINE_LOG_WARN(std::format("The selection outline is skipped in the frames whose UploadRing segment has no room for it (about {} bytes needed).", neededBytes));
                m_hasWarnedRingShortage = true;
            }
            return;
        }

        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        // 1. 印の的を 0 で消し、縁を付ける物を、深度を見ずに 1 で描く
        context.BindTarget(m_mask);
        m_mask.Clear(commandList);
        m_drawer.NewPass();
        bool isRingFull = false;
        for (const std::span<const RenderItem> items : itemLists) {
            for (const RenderItem& item : items) {
                if (!isRingFull && IsHighlighted(item)) {
                    isRingFull = !m_drawer.Draw(context, item, kMaskValue, DepthStencilStateType::Disabled);
                }
            }
        }
        // 2. 印の的を読む状態にして出力（編集用の的）へ戻し、全画面の三角形で縁を混ぜて塗る（溢れたフレームは塗らない。Error は UploadRing が出してある）
        context.m_stateTracker.Transition(m_mask.GetColor(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindBackBuffer();
        if (!isRingFull) {
            PipelineStateKey key{};
            key.m_shader = m_outlineShader.get();
            key.m_shaderVersion = m_outlineShader->GetVersion();
            key.m_rasterizer = RasterizerStateType::CullBack;
            key.m_depthStencil = DepthStencilStateType::Disabled;
            key.m_blend = BlendStateType::AlphaBlend;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = context.GetTargetColorFormat();
            key.m_depthFormat = context.GetTargetDepthFormat();
            key.m_sampleCount = context.GetTargetSampleCount();
            ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
            MaterialCB constants{};
            constants.g_custom[0] = kOutlineColor;
            if (pipelineState != nullptr && m_materialConstants.WriteAndBind(context.m_device.GetUploadRing(), commandList, kRootParameterMaterialCB, constants)) {
                commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, m_mask.GetColorSrvIndex(), kPostEffectSourceTextureSlot);
                commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                commandList->SetPipelineState(pipelineState);
                commandList->DrawInstanced(kFullScreenVertexCount, 1, 0, 0);
            }
        }
        // 後のパスのために、ルートシグネチャと PSO と描く先と、テクスチャの番号を置き直す
        m_renderSystem->RestoreFrameBindings(context);
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
