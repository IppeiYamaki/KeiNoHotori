#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <cstdint>
#include <memory>

#include "Engine/Render/IRenderPass.h"

namespace Engine {
    class DebugDraw;
    class PipelineStateCache;
    struct PipelineStateKey;
    class Shader;

    /// @brief DebugDraw に積まれた線を描くパス。TransparentPass、ParticlePass、PostEffectPass、SpritePass の後に描く（線を、透明の物（ガラスなど）と粒と
    ///        画面の 2D の四角（UI）の上に出し、ブルームで光らせないため）。
    /// @note  深度を見ずに、いつも手前に描く（深度を比べも書きもしない PSO。DepthStencilStateType::Disabled）。状態は PSO に焼いてあるので、D3D11 のように
    ///        描いた後に深度の状態を既定へ戻すことは無い。線の頂点は、毎フレーム UploadRing の今の区画から切り出して書く（D3D11 の WRITE_DISCARD の
    ///        頂点バッファの代わり。2 の段のデモの三角形（3 の段の 0 準備で消した DemoMeshPass）が使っていた道を引き継ぐ）。区画の残り
    ///        （RenderContext::GetUsableRingBytes。後の物のために残す枠を除いた残り）に入らない分の線は描かず、Warn を 1 回出す。描く先は出力のまま。
    ///        2 つの視点を描くフレーム（Debug の Scene の窓。8c-2）は、頂点を初めに描く視点で 1 回だけ書き、後の視点は同じ番地を使う（線は world の値で、
    ///        視点に依らない。区画を 2 回分使わない）。
    ///        ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。
    class DebugLinePass final : public IRenderPass {
    public:
        /// @param debugDraw 線を読む DebugDraw（借用。Application が所有し、このパスより後に解放する）
        explicit DebugLinePass(const DebugDraw& debugDraw);
        ~DebugLinePass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        DebugLinePass(const DebugLinePass&) = delete;
        DebugLinePass& operator=(const DebugLinePass&) = delete;

        /// @brief 標準の DebugLine シェーダーと PSO の表を借り、線の PSO を作っておく。
        /// @return 成功したら true（シェーダーが無いか、PSO を作れなければ Error を出して false）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"DebugLinePass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }

    private:
        /// @brief 線の PSO の鍵（DebugLine + 両面 + 深度を見ない + 混ぜない + 線 + 裏のバッファと深度バッファの形式。版はシェーダーの今の版）。
        [[nodiscard]] PipelineStateKey MakePipelineStateKey() const;

        const DebugDraw* m_debugDraw = nullptr;         ///< 借用
        std::shared_ptr<Shader> m_shader;               ///< 標準の DebugLine シェーダー（RenderSystem と共有する。PSO の鍵が指す）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem が持つ。パスを終えた後に手放す）
        bool m_hasWarnedOverflow = false;               ///< 区画の残りに入らない線を描かなかったことを Warn したか（1 回だけ）
        std::uint64_t m_vertexFrameNumber = 0;          ///< 線の頂点を書いたフレームの、リングの通し番号（UploadRing::GetFrameNumber。0 はまだ書いていない。8c-2）
        std::uint64_t m_vertexGpu = 0;                  ///< 書いた頂点の GPU の番地（書いたフレームの間だけ有効）
        std::size_t m_vertexLineCount = 0;              ///< 書いた線の本数
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
