#include "Engine/Render/EditorPickPass.h"

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/EditorPicking.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 区画の終わりに残す大きさ（定数の 1 枠。ParticlePass と同じ。後に区画の残りを数えずに定数を切り出すパスのため）。
        constexpr std::uint64_t kReservedTailBytes = UploadRing::kDefaultAlignment;

        /// @brief 番号の的に描く要求か（持ち主がある）。
        [[nodiscard]] bool IsPickable(const RenderItem& item) { return item.m_pickOwner.HasOwner(); }
    } // namespace

    EditorPickPass::EditorPickPass(EditorPicking& picking)
        : m_picking(&picking) {}

    EditorPickPass::~EditorPickPass() { Finalize(); }

    bool EditorPickPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_renderSystem != nullptr) {
            return true;
        }
        if (!m_drawer.Initialize(renderSystem)) {
            return false; // Error は描く部品が出す
        }
        m_device = &device;
        m_renderSystem = &renderSystem;
        m_hasWarnedTargetFailure = false;
        m_hasWarnedRingShortage = false;
        return true;
    }

    void EditorPickPass::Finalize() {
        m_target.Destroy();
        m_drawer.Finalize();
        m_renderSystem = nullptr;
        m_device = nullptr;
    }

    void EditorPickPass::OnResize(RenderViewId view, int width, int height) {
        if (view != RenderViewId::Editor) {
            return;
        }
        m_width = width;
        m_height = height;
        // 作ってある的だけを大きさに合わせる（作っていなければ、最初に描くときに作る。作り直しに失敗したら手放し、次に描くときに Create で作り直す）
        if (m_target.IsCreated() && !m_target.Resize(*m_device, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height))) {
            m_target.Destroy();
        }
    }

    bool EditorPickPass::EnsureTarget() {
        if (m_target.IsCreated()) {
            return true;
        }
        if (m_width <= 0 || m_height <= 0) {
            return false;
        }
        RenderTargetDesc desc;
        desc.m_width = static_cast<std::uint32_t>(m_width);
        desc.m_height = static_cast<std::uint32_t>(m_height);
        desc.m_colorFormat = RenderTargetColorFormat::R32Uint;
        desc.m_depthFormat = RenderTargetDepthFormat::Depth32Float;
        if (!m_target.Create(*m_device, desc, L"EditorPickTarget")) {
            if (!m_hasWarnedTargetFailure) {
                ENGINE_LOG_WARN(std::format("The Scene view pick target ({}x{}) could not be created; clicking in the Scene view does not select objects.", m_width, m_height));
                m_hasWarnedTargetFailure = true;
            }
            return false;
        }
        return true;
    }

    void EditorPickPass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_renderSystem != nullptr, "EditorPickPass is not initialized.");
        // 編集用の視点で、頼みのあるフレームだけ描く
        if (context.m_viewFrame.m_id != RenderViewId::Editor) {
            return;
        }
        const std::optional<EditorPickRequest> request = m_picking->TakeRequest();
        if (!request) {
            return;
        }
        // 頼みの画素が的の外（窓の大きさを変えた直後など）なら、捨てる（選びは変わらない）
        if (!EnsureTarget() || request->m_x >= static_cast<std::uint32_t>(m_width) || request->m_y >= static_cast<std::uint32_t>(m_height)) {
            return;
        }
        const RenderQueue& queue = context.m_frame.m_queue;
        const std::span<const RenderItem> itemLists[] = { queue.GetOpaqueItems(), queue.GetTransparentItems() };
        // リングの残りが、全部の要求の定数と骨の行に足りなければ、頼みを捨てる（描きかけで溢れると UploadRing が Error を出すため。後の物の枠も残す）
        std::uint64_t neededBytes = kReservedTailBytes + EditorPickItemDrawer::EstimatePassRingBytes();
        const RenderItem* previousItem = nullptr;
        for (const std::span<const RenderItem> items : itemLists) {
            for (const RenderItem& item : items) {
                if (IsPickable(item)) {
                    neededBytes += EditorPickItemDrawer::EstimateRingBytes(item, previousItem);
                    previousItem = &item;
                }
            }
        }
        if (context.GetUsableRingBytes(UploadRing::kDefaultAlignment) < neededBytes) {
            if (!m_hasWarnedRingShortage) {
                ENGINE_LOG_WARN(std::format("The Scene view click is ignored because the UploadRing segment has no room for the pick pass (about {} bytes needed).", neededBytes));
                m_hasWarnedRingShortage = true;
            }
            return;
        }

        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        // 番号の的を 0 で消し、深度を 1 で消す。シザーはクリックの 1 画素（Viewport は的の大きさのまま。BindTarget が置く）
        context.BindTarget(m_target);
        m_target.Clear(commandList);
        const D3D12_RECT scissor{ static_cast<LONG>(request->m_x), static_cast<LONG>(request->m_y), static_cast<LONG>(request->m_x + 1), static_cast<LONG>(request->m_y + 1) };
        commandList->RSSetScissorRects(1, &scissor);
        m_drawer.NewPass();

        // 不透明の列、透明の列の順に、持ち主のある要求を、深度を比べて書きながら描く。番号は描いた順の位置 + 1（持ち主の表の位置 + 1）
        std::vector<EditorPickOwner> owners;
        bool isRingFull = false;
        for (const std::span<const RenderItem> items : itemLists) {
            for (const RenderItem& item : items) {
                if (isRingFull || !IsPickable(item)) {
                    continue;
                }
                owners.push_back(item.m_pickOwner);
                // リングが溢れたら、後は描かない（見積もったので、ふつうは起きない。Error は UploadRing が出す）
                isRingFull = !m_drawer.Draw(context, item, static_cast<std::uint32_t>(owners.size()), DepthStencilStateType::ReadWrite);
            }
        }
        // 1 画素を読み戻す命令（的を COPY_SOURCE へ移して写し、描く状態へ戻す）と、番号から持ち主への表を覚える
        m_picking->RecordReadback(commandList, context.m_stateTracker, m_target.GetColor(), *request, std::move(owners));
        // 後のパスのために、描く先を出力（編集用の的）へ戻し、ルートシグネチャと PSO と Viewport とシザーを置き直す（番号の的を描く先に残さない）
        context.BindBackBuffer();
        m_renderSystem->RestoreFrameBindings(context);
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
