#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <cstdint>
#include <memory>

#include "Engine/Render/IRenderPass.h"

namespace Engine {
    class PipelineStateCache;
    struct PipelineStateKey;
    class Shader;

    /// @brief 編集用の視点（Debug の Scene の窓。8c-2）にだけ、RenderFrame::m_editorLines の線（格子。8c-2c）を、深度を見て描くパス。AmbientOcclusionPass の後、
    ///        PostEffectPass の前に描く（場面の的に深度を見て描くので、手前の不透明の物に隠れ、ポストエフェクトも掛かる。深度を書かない透明の物と粒は線を隠さず、その奥の線が上に出る。遮蔽の後なので、線は暗くならない）。
    /// @note  デバッグの線（DebugLinePass）と同じシェーダー（StandardShader::DebugLine）と頂点の形（VertexPositionColor）を使い、深度を比べて書かない PSO
    ///        （DepthStencilStateType::ReadOnly）で描く。形式とサンプルの数は今の描く先（場面の的。多重サンプルのこともある）から取り、PSO は描く先の形式ごとに、
    ///        最初に描くときに作る。描く先は替えない（前のパスが置いた物のまま）。
    ///        線の頂点は、描くたびに UploadRing の今の区画から切り出す。区画の残り（RenderContext::GetUsableRingBytes）から、後の PostEffectPass が残りを数えずに
    ///        切り出す定数の 1 枠を除いた分に入る線だけを描き、入らない分があれば Warn を 1 回出す（FW12-GPU-004）。メインの視点の後の束は、編集用の視点の
    ///        この分を区画の終わりに残す（RenderSystem。EstimateEditorLineRingBytes）。メインの視点では何もしない。
    ///        ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。
    class EditorLinePass final : public IRenderPass {
    public:
        EditorLinePass() = default;
        ~EditorLinePass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        EditorLinePass(const EditorLinePass&) = delete;
        EditorLinePass& operator=(const EditorLinePass&) = delete;

        /// @brief 標準の DebugLine シェーダーと PSO の表を借りる（PSO は、描く先の形式ごとに、最初に描くときに作る）。
        /// @return 成功したら true（シェーダーが無ければ Error を出して false）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"EditorLinePass"; }
        /// @brief 編集用の視点に描く（描くのは編集用の視点だけ。8c-2c）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では描かない（PT0）

    private:
        /// @brief 線の PSO の鍵（DebugLine + 両面 + 深度を比べるだけ + 混ぜない + 線 + 今の描く先の形式とサンプルの数。版はシェーダーの今の版）。
        [[nodiscard]] PipelineStateKey MakePipelineStateKey(const RenderContext& context) const;

        std::shared_ptr<Shader> m_shader;               ///< 標準の DebugLine シェーダー（RenderSystem と共有する。PSO の鍵が指す）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem が持つ。パスを終えた後に手放す）
        bool m_hasWarnedOverflow = false;               ///< 区画の残りに入らない線を描かなかったことを Warn したか（1 回だけ）
    };

    /// @brief lineCount 本の編集用の線の頂点を、EditorLinePass が切り出すのに要るリングの大きさ（バイト。後の定数を 256 の境界へ切り上げる余りを含む。0 本なら 0）。
    ///        RenderSystem が、編集用の視点も描くフレームの、メインの視点の後の束で、区画の終わりに残す大きさに足す（8c-2c。FW12-GPU-004）。
    [[nodiscard]] std::uint64_t EstimateEditorLineRingBytes(std::size_t lineCount);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
