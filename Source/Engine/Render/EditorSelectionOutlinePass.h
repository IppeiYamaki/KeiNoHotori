#pragma once

#if ENGINE_DEBUG_TOOLS

#include <memory>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/EditorPickItemDrawer.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/ShaderConstants.h"

namespace Engine {
    class EditorPicking;
    class GraphicsDevice;
    class Shader;
    struct RenderItem;

    /// @brief Debug の Scene の窓で選んだ物（と子孫）に、Unity のようなオレンジの縁を重ねるパス（レーン E）。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001。AddStandardDebugRenderPasses が、EditorPickPass の後に足す）。編集用の視点（RenderViewId::Editor）だけに描き、
    ///        Game の窓（メインの視点）には出さない。縁を付ける物（EditorPicking::GetHighlightOwners）の要求が無いフレームは何もしない（D3D12 を呼ばず、リングも使わない）。
    ///        1. 印の的（自前の R32_UINT。深度なし。大きさは編集用の出力と同じ）を 0 で消し、縁を付ける物の要求（不透明と透明の列）を、EditorPickItemDrawer で
    ///           深度を見ずに 1 で描く（隠れた所の形も印になる。両面と切り抜きとスキンは EditorPickPass と同じ扱い）。
    ///        2. 印の的を読む状態にして、出力（編集用の的）へ戻し、全画面の三角形（EditorSelectionOutlinePS）で、印の外の 2 画素の幅を縁の色で混ぜて塗る。
    ///        縁の色は kOutlineColor（見た目の値。ポストエフェクトの後の出力に直接塗るので、線形に直さない）。隠れた所の縁も同じ色（計画の「薄くする」は、
    ///        場面の深度を読む形が要るので、後の段にした）。描く前にリングの残りを数え、足りなければそのフレームは描かない（Warn は 1 回）。
    ///        描いた後、RenderSystem::RestoreFrameBindings で、後のパスのために結び付けを置き直す。
    class EditorSelectionOutlinePass final : public IRenderPass {
    public:
        /// @param picking 縁を付ける物を読む（借用。このパスより長く生きる。Application が持つ）
        explicit EditorSelectionOutlinePass(const EditorPicking& picking);
        ~EditorSelectionOutlinePass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        EditorSelectionOutlinePass(const EditorSelectionOutlinePass&) = delete;
        EditorSelectionOutlinePass& operator=(const EditorSelectionOutlinePass&) = delete;

        /// @brief 標準の EditorSelectionOutline シェーダーと PSO の表を借り、印を描く部品を初期化する。印の的は最初に描くときに作る。
        /// @return 成功したら true（シェーダーが無ければ Error を出して false）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize(RenderViewId view, int width, int height) override;
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"EditorSelectionOutlinePass"; }
        /// @brief 編集用の視点にも描く（メインの視点では何もしない）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }

    private:
        /// @brief 縁を付ける物の要求か。
        [[nodiscard]] bool IsHighlighted(const RenderItem& item) const;

        /// @brief 印の的を、覚えた大きさで作る（作ってあれば何もしない）。
        /// @return 作ってあれば true（作れなければ Warn を 1 回出して false）
        [[nodiscard]] bool EnsureMask();

        const EditorPicking* m_picking = nullptr;           ///< 借用
        GraphicsDevice* m_device = nullptr;                 ///< 借用（印の的を作る）
        RenderSystem* m_renderSystem = nullptr;             ///< 借用（描いた後の結び付けの置き直し）
        PipelineStateCache* m_pipelineStates = nullptr;     ///< 借用
        std::shared_ptr<Shader> m_outlineShader;            ///< 標準の EditorSelectionOutline シェーダー（縁を塗る全画面の三角形）
        EditorPickItemDrawer m_drawer;                      ///< 縁を付ける物を印の的に描く部品
        ConstantBuffer<MaterialCB> m_materialConstants;     ///< b2（縁を塗るときの色。g_custom[0]）
        RenderTarget m_mask;                                ///< 印の的（R32_UINT。深度なし）
        int m_width = 0;                                    ///< 編集用の出力の幅（OnResize(Editor)。0 はまだ知らない）
        int m_height = 0;                                   ///< 同じく高さ
        bool m_hasWarnedTargetFailure = false;              ///< 印の的を作れない Warn を出したか（1 回）
        bool m_hasWarnedRingShortage = false;               ///< リングの残りが足りずに描かなかった Warn を出したか（1 回）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
