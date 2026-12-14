#pragma once

#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/RenderItemDrawer.h"

namespace Engine {
    /// @brief 透明の列の RenderItem（RenderQueue::GetTransparentItems）を、物ごとにカメラから遠い順に、深度を書かずに混ぜて描くパス。
    ///        OutlinePass と AtmospherePass（霞。9e2w の a⑤）の後、ParticlePass の前に描く（Engine の標準のシェーダーは、MaterialCB の印で自分で霞を掛ける。標準のパスの並びと理由は StandardRenderPasses.h）。
    /// @note  要求は、パスが 1 つ持つ描く部品（RenderItemDrawer）が描く。深度は LESS_EQUAL で比べて書かず（ReadOnly。不透明の物の奥は隠れ、透明の物どうしは
    ///        消し合わない）、乗算済みでないアルファで混ぜる（AlphaBlend）。両面の Material は裏も描く（描く部品が Material ごとに PSO の鍵を作る）。
    ///        D3D11 のように状態を置いて戻すことは無い（PSO に焼いてある）。透明の列が空なら、何もせずに戻る。
    class TransparentPass final : public IRenderPass {
    public:
        TransparentPass() = default;
        ~TransparentPass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        TransparentPass(const TransparentPass&) = delete;
        TransparentPass& operator=(const TransparentPass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"TransparentPass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では描かない（PT0）
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; } ///< 場面の束の終わり（7d の ③。後の束の頭は、この束の終わりの描く先から）

    private:
        RenderItemDrawer m_drawer; ///< 要求を描く部品
    };
} // namespace Engine
