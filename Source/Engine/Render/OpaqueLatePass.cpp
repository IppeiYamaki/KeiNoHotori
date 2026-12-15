#include "Engine/Render/OpaqueLatePass.h"

#include "Engine/Render/HiZPass.h"
#include "Engine/Render/MeshletCullDebug.h"
#include "Engine/Render/OcclusionCulling.h"

namespace Engine {
    OpaqueLatePass::~OpaqueLatePass() { Finalize(); }

    bool OpaqueLatePass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        if (!m_drawer.Initialize(device, renderSystem)) {
            Finalize();
            return false;
        }
        return true;
    }

    void OpaqueLatePass::Finalize() { m_drawer.Finalize(); }

    void OpaqueLatePass::Draw(RenderContext& context) {
        // 2 段目: 同じフレームの山で試し、履歴を書き、見えて 1 段目で描かなかった物を描く（山の無い視点は全部見えた扱い）
        m_occlusion->RecordPhase2(context, m_drawer, m_hiZPass->FindViewFrame(context));
#if ENGINE_DEBUG_TOOLS
        // メッシュシェーダーの道の塊の数え札を、間隔ごとに読み戻す（メインの視点だけ。数を足すパスより後ならどこでもよい。DOD-2 の ⑫b）
        if (context.m_viewFrame.m_meshletCullDebug != nullptr) {
            context.m_viewFrame.m_meshletCullDebug->RecordReadback(context);
        }
#endif
    }
} // namespace Engine
