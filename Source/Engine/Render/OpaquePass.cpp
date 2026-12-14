#include "Engine/Render/OpaquePass.h"

#include "Engine/Render/RenderFrame.h"

namespace Engine {
    OpaquePass::~OpaquePass() { Finalize(); }

    bool OpaquePass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        if (!m_drawer.Initialize(device, renderSystem) || !m_occlusion.Initialize(device, renderSystem)) {
            Finalize();
            return false;
        }
        return true;
    }

    void OpaquePass::Finalize() {
        m_occlusion.Finalize();
        m_drawer.Finalize();
    }

    void OpaquePass::Draw(RenderContext& context) {
        // 深度は比べて書き、混ぜない。両面かどうかは描く部品が Material ごとに決める。状態は PSO に焼いてあるので、戻す物は無い
        // 遮蔽のカリングに載せられる組は描く部品が描かずに渡し、前のフレームに見えた物を 1 段目として最後に描く（DOD-2 の ⑧'）
        m_occlusion.BeginView(context);
        m_drawer.Draw(context, context.m_frame.m_queue.GetOpaqueItems(), DepthStencilStateType::ReadWrite, BlendStateType::Opaque, &m_occlusion);
        m_occlusion.RecordPhase1(context, m_drawer);
    }
} // namespace Engine
