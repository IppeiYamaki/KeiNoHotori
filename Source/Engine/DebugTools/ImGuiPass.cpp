#include "Engine/DebugTools/ImGuiPass.h"

#if ENGINE_DEBUG_TOOLS

#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Utility/Logger.h"
#include "ThirdParty/imgui/imgui.h"
#include "ThirdParty/imgui/imgui_impl_dx12.h"

namespace Engine {
    bool ImGuiPass::Initialize([[maybe_unused]] GraphicsDevice& device, [[maybe_unused]] RenderSystem& renderSystem) {
        if (ImGui::GetCurrentContext() == nullptr) {
            ENGINE_LOG_ERROR("failed: ImGui context is not created.");
            return false;
        }
        return true;
    }

    void ImGuiPass::Draw(RenderContext& context) {
        // ImGui の窓に出す的（Debug の最後の的（8c-1）と、編集用の的（8c-2）。Game の窓と Scene の窓が ImGui::Image で読む）を、読む状態へ遷移させ、本物の裏のバッファを置く
        // （遷移はこの束の列にためて、BindSwapChainBuffer が置く前に出す。FW12-GPU-005）。的は、次に描くフレームの前の束の終わりで、RenderSystem が描く状態に戻す。
        // 編集用の的は、このフレームに描いていなくても、作ってあれば読む状態にする（作った後、まだ 1 回も描いていない的を、Scene の窓が読むフレームのため）
        for (RenderTarget* const target : context.m_displayTargets) {
            context.m_stateTracker.Transition(target->GetColor(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
        context.BindSwapChainBuffer();
        // 画面が最小化されて大きさが 0 のときは、バックエンドが描かずに戻る（テクスチャの更新も、次に描くフレームへ持ち越す）。
        // バックエンドは、字のアトラスのテクスチャを作るとき（最初のフレームと、アトラスが満ちて大きくするとき）と、新しい字形をアトラスに足したフレーム
        // （ImGui 1.92 は字形を使ったときに作る。数字や漢字が初めて出たとき、見出しを初めて開いたとき、言語の切り替え、デモの窓など）に、ここで自分の
        // コマンドリストでテクスチャを写し、キューに出して CPU で待つ（そのフレームが少し止まる。1 フレームの中で足した字形は、まとめて 1 回）
        ImGui::Render();
        ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), context.m_commandList);
        // バックエンドが置いたままのルートシグネチャと PSO と Viewport と Scissor は戻さない（このパスは後の束の最後。後に描くパスは無い）
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
