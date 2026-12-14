#pragma once

#if ENGINE_DEBUG_TOOLS

#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/EditorPickItemDrawer.h"
#include "Engine/Render/IRenderPass.h"

namespace Engine {
    class EditorPicking;
    class GraphicsDevice;

    /// @brief Debug の Scene の窓のクリックで物を選ぶ「物の番号の的」を描き、クリックの 1 画素を読み戻すパス（レーン E）。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001。AddStandardDebugRenderPasses が足す）。編集用の視点（RenderViewId::Editor）を描くフレームのうち、
    ///        EditorPicking に頼みがあるフレームだけ描く（ほかのフレームと、メインの視点では何もしない。D3D12 を 1 回も呼ばず、リングも使わない）。
    ///        的は自前の R32_UINT（番号）と D32_FLOAT（深度）で、大きさは編集用の出力と同じ（OnResize(Editor)。作るのは最初に描くとき）。番号 0 で消し、
    ///        シザーをクリックの 1 画素にして（頂点の処理だけが全部の物に掛かる）、不透明の列と透明の列の要求のうち持ち主（RenderItem::m_pickOwner）のある物を、
    ///        深度を比べて書きながら描く（透明の物も深度を書いて当てる。Unity と同じく、見えている透明の物も選べる）。番号は、描いた順の位置 + 1。
    ///        描くのは EditorPickItemDrawer（標準の EditorPick シェーダー。スキンの要求はスキンの版で、描いた姿勢のまま当たる。両面と切り抜きの扱いも、そこに書く）。
    ///        輪郭線（OutlinePass の殻）と、粒・UI・草木のように持ち主の無い要求は描かない（選べない。問 S6・S7）。メッシュシェーダーの要求は無い（本体は頂点シェーダー）。
    ///        描いた後、EditorPicking::RecordReadback で 1 画素を写す命令を記録し、RenderSystem::RestoreFrameBindings で、後のパスのために結び付けを置き直す。
    ///        描く前に、リングの区画の残り（RenderContext::GetUsableRingBytes）が、定数と骨の行の分に足りるかを見て、足りなければ頼みを捨てる（Warn は 1 回）。
    class EditorPickPass final : public IRenderPass {
    public:
        /// @param picking 頼みを取り、読み戻しを記録する先（借用。このパスより長く生きる。Application が持つ）
        explicit EditorPickPass(EditorPicking& picking);
        ~EditorPickPass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        EditorPickPass(const EditorPickPass&) = delete;
        EditorPickPass& operator=(const EditorPickPass&) = delete;

        /// @brief 描く部品を初期化する（標準の EditorPick シェーダーと PSO の表と白のテクスチャを借りる）。的は最初に描くときに作る。
        /// @return 成功したら true（シェーダーが無ければ Error を出して false）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize(RenderViewId view, int width, int height) override;
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"EditorPickPass"; }
        /// @brief 編集用の視点にも描く（メインの視点では何もしない）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }

    private:
        /// @brief 的を、覚えた大きさで作る（作ってあれば何もしない）。
        /// @return 作ってあれば true（作れなければ Warn を 1 回出して false）
        [[nodiscard]] bool EnsureTarget();

        EditorPicking* m_picking = nullptr;              ///< 借用
        GraphicsDevice* m_device = nullptr;              ///< 借用（的を作る）
        RenderSystem* m_renderSystem = nullptr;          ///< 借用（描いた後の結び付けの置き直し）
        EditorPickItemDrawer m_drawer;                   ///< 要求を番号で描く部品
        RenderTarget m_target;                           ///< 番号の的（R32_UINT）と深度（D32_FLOAT）
        int m_width = 0;                                 ///< 編集用の出力の幅（OnResize(Editor)。0 はまだ知らない）
        int m_height = 0;                                ///< 同じく高さ
        bool m_hasWarnedTargetFailure = false;           ///< 的を作れない Warn を出したか（1 回）
        bool m_hasWarnedRingShortage = false;            ///< リングの残りが足りずに頼みを捨てた Warn を出したか（1 回）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
