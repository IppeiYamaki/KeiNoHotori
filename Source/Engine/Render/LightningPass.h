#pragma once

#include <memory>

#include "Engine/Render/IRenderPass.h"

namespace Engine {
    class PipelineStateCache;
    class Shader;

    /// @brief 稲妻の帯を描くパス（天気の見た目の w4）。RenderFrame::m_lightning（折れ線の点と幅と色）を、カメラを向く帯（区間ごとに 4 頂点。LightningVS / PS）で、
    ///        加算で描く（深度は読むだけ。HDR で明るく、ブルームで光る）。メインの視点だけ。GPU の粒の土台の後、ポストエフェクトの前に置く。
    /// @note  点の数が 2 未満のフレームは、D3D12 を 1 回も呼ばない（雷の無い絵はビットまで同じ）。
    class LightningPass final : public IRenderPass {
    public:
        LightningPass() = default;
        ~LightningPass() override;
        LightningPass(const LightningPass&) = delete;
        LightningPass& operator=(const LightningPass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では描かない
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"LightningPass"; }

    private:
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用
        std::shared_ptr<Shader> m_shader;               ///< 標準の Lightning
    };
} // namespace Engine
