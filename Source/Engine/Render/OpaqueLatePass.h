#pragma once

#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/RenderItemDrawer.h"

namespace Engine {
    class HiZPass;
    class OcclusionCulling;

    /// @brief 遮蔽のカリングの 2 段目（DOD-2 の ⑧'）。深度の山（HiZPass）の後に、同じフレームの山で候補を試し、見えて 1 段目で描かなかった物を描くパス。
    /// @note  位置は HiZPass の後・草木のパスの前（場面の束）。候補の無い視点と、遮蔽を切ってある視点は何もしない。山の無い視点は、全部見えた扱いで描く。
    class OpaqueLatePass final : public IRenderPass {
    public:
        /// @param occlusion 遮蔽のカリング（OpaquePass が持つ。借用。このパスより後に終える）
        /// @param hiZPass   深度の山（借用。このパスより後に終える）
        OpaqueLatePass(OcclusionCulling& occlusion, const HiZPass& hiZPass) : m_occlusion(&occlusion), m_hiZPass(&hiZPass) {}
        ~OpaqueLatePass() override; ///< Finalize を呼ぶ（CPP-OWN-004）

        OpaqueLatePass(const OpaqueLatePass&) = delete;
        OpaqueLatePass& operator=(const OpaqueLatePass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"OpaqueLatePass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（P6。Scene の窓も自分の履歴で遮蔽する）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; }

    private:
        OcclusionCulling* m_occlusion = nullptr; ///< 借用
        const HiZPass* m_hiZPass = nullptr;      ///< 借用
        RenderItemDrawer m_drawer;               ///< 2 段目の組を描く部品
    };
} // namespace Engine
