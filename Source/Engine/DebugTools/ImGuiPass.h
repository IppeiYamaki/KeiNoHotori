#pragma once

#if ENGINE_DEBUG_TOOLS

#include "Engine/Render/IRenderPass.h"

namespace Engine {
    /// @brief ImGui のフレームを閉じて（ImGui::Render）、窓を描くパス。後の束の最後に描く（IsDrawnLast。RenderSystem::AddPass は、後から足したパスをこの前に入れる）。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。AddStandardDebugRenderPasses が足し、RenderSystem が所有する。
    ///        ImGui のコンテキストとバックエンドは DebugImGuiSystem が作って壊す（このパスは持たない）。
    ///        Debug の出力は最後の的（RenderContext::m_outputTarget。8c-1）なので、ほかのパス（Game のパスも）は的に描き、このパスが的を読む状態
    ///        （PIXEL_SHADER_RESOURCE。Game の窓が ImGui::Image で読む）へ遷移させてから、本物の裏のバッファを置いて（RenderContext::BindSwapChainBuffer）ImGui を描く。
    ///        読む状態にするのは、ImGui の窓に出す的の全部（RenderContext::m_displayTargets。最後の的と、Debug の Scene の窓に出す編集用の的。8c-2）。
    ///        ImGui の DX12 のバックエンドは、自分のルートシグネチャと PSO、Viewport、描く命令ごとの Scissor を後の束のコマンドリストに置き、元に戻さない
    ///        （D3D11 のバックエンドは戻していた）。このパスは最後に描くので、置き直さない（8c-1 の前は終わりに RenderSystem::RestoreFrameBindings を呼んでいた。
    ///        本物の裏のバッファを置いた後に呼ぶと、アサートで止まる）。
    class ImGuiPass final : public IRenderPass {
    public:
        ImGuiPass() = default;
        ~ImGuiPass() override = default;
        ImGuiPass(const ImGuiPass&) = delete;
        ImGuiPass& operator=(const ImGuiPass&) = delete;

        /// @brief ImGui のコンテキストが作られているかを確かめる（資源は持たない）。
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;

        /// @brief 何もしない（バックエンドは DebugImGuiSystem が終える。RenderSystem の Finalize はその後に呼ばれるので、ここで ImGui を触らない）。
        void Finalize() override {}

        /// @brief ImGui の窓に出す的（最後の的と編集用の的）を読む状態にし、本物の裏のバッファを置いて、DebugImGuiSystem::NewFrame で始めた ImGui のフレームを閉じて描く。
        void Draw(RenderContext& context) override;

        /// @brief 何もしない（ImGui のバックエンドはバックバッファを持たない）。
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"ImGuiPass"; }

        /// @brief 後の束の最後に描く（ImGui の窓をほかの全部の上に描き、最後の的を読む状態にするため。8c-1）。
        [[nodiscard]] bool IsDrawnLast() const override { return true; }
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
