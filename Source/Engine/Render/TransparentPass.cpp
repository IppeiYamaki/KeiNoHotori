#include "Engine/Render/TransparentPass.h"

#include <span>

#include "Engine/Render/RenderFrame.h"

namespace Engine {
    TransparentPass::~TransparentPass() { Finalize(); }

    bool TransparentPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        if (!m_drawer.Initialize(device, renderSystem)) {
            Finalize();
            return false;
        }
        return true;
    }

    void TransparentPass::Finalize() { m_drawer.Finalize(); }

    void TransparentPass::Draw(RenderContext& context) {
        const std::span<const RenderItem> items = context.m_frame.m_queue.GetTransparentItems();
        // 透明の物が無ければ、何もしない（PSO も置かない）
        if (items.empty()) {
            return;
        }
        // 深度は LESS_EQUAL で比べて書かず、乗算済みでないアルファで混ぜる（RenderQueue::Sort がカメラから遠い順に並べてある）。
        // 両面かどうかは描く部品が Material ごとに決める。状態は PSO に焼いてあるので、戻す物は無い
        m_drawer.Draw(context, items, DepthStencilStateType::ReadOnly, BlendStateType::AlphaBlend);
    }
} // namespace Engine
