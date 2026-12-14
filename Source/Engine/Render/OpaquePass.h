#pragma once

#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/OcclusionCulling.h"
#include "Engine/Render/RenderItemDrawer.h"

namespace Engine {
    /// @brief 不透明の列の RenderItem（RenderQueue::GetOpaqueItems）を、並べ替えた順（層 → Material → 層の中の順）に描くパス。
    /// @note  要求は、パスが 1 つ持つ描く部品（RenderItemDrawer）が描く。深度は比べて書き（ReadWrite）、混ぜない（Opaque）。両面の Material は裏も描く
    ///        （描く部品が Material ごとに PSO の鍵を作る）。D3D11 のように状態を置いて戻すことは無い（PSO に焼いてある）。描く先は出力のまま
    ///        （R-2 の SceneTargetPass が、効果の on のフレームと、MSAA が 2 以上のフレーム（9aa）に場面の的へ切り替える）。
    class OpaquePass final : public IRenderPass {
    public:
        OpaquePass() = default;
        ~OpaquePass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        OpaquePass(const OpaquePass&) = delete;
        OpaquePass& operator=(const OpaquePass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void PrepareFrame(const RenderFrame& frame) override { m_occlusion.PrepareFrame(frame); } ///< 遮蔽のバッファをフレームの外で作る
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"OpaquePass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; }                        ///< パストレースの視点では描かない（PT0）
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; } ///< 場面の束（7d の ③）

        /// @brief 遮蔽のカリング（DOD-2 の ⑧'。HiZPass と OpaqueLatePass が借りる。このパスより先に終える）。
        [[nodiscard]] OcclusionCulling& GetOcclusionCulling() { return m_occlusion; }

    private:
        RenderItemDrawer m_drawer;    ///< 要求を描く部品
        OcclusionCulling m_occlusion; ///< 遮蔽のカリング（載せられる組は 1 段目だけをここで描き、2 段目は OpaqueLatePass が描く。DOD-2 の ⑧'）
    };
} // namespace Engine
