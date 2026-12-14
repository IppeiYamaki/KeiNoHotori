#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <memory>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Render/SkinnedDrawBindings.h"

namespace Engine {
    struct RenderContext;
    class RenderSystem;
    class Shader;
    class Texture;
    struct RenderItem;

    /// @brief 要求を、標準の EditorPick シェーダーで、1 つの 32 ビットの値（番号か印）として R32_UINT の的に描く部品（レーン E）。EditorPickPass（番号の的）と
    ///        EditorSelectionOutlinePass（選んだ物の印の的）が 1 つずつ持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。資源を持たない（定数と骨の行は UploadRing から切り出す）。
    ///        両面の Material は裏も描き、切り抜きの Material は基本色のテクスチャのアルファで穴を捨てる（EditorPickPS）。スキンの要求はスキンの版で、描いた姿勢のまま。
    ///        値は MaterialCB の g_custom[0].x に asfloat で入れる（Material の値のうち、基本色と切り抜きの境目だけを写す）。
    ///        ワールド行列は、このフレームの物の表から読む（b1 に要求の番号を置く。RenderContext::BindObject。DOD-1 の ③）。
    ///        置き直しの省きはしない（要求ごとに PSO、b1、b2、テクスチャの番号 0、Mesh を全部置く。描く物は少ない前提）。
    ///        使い方: パスの Draw の頭で NewPass、要求ごとに Draw。
    class EditorPickItemDrawer final {
    public:
        EditorPickItemDrawer() = default;
        ~EditorPickItemDrawer(); ///< Finalize を呼ぶ（CPP-OWN-004）
        EditorPickItemDrawer(const EditorPickItemDrawer&) = delete;
        EditorPickItemDrawer& operator=(const EditorPickItemDrawer&) = delete;

        /// @brief 標準の EditorPick シェーダーと PSO の表と白のテクスチャを借りる。
        /// @return シェーダーが読めていれば true（無ければ Error を出して false）
        [[nodiscard]] bool Initialize(RenderSystem& renderSystem);

        /// @brief 借りた物を忘れる。何度呼んでもよい。
        void Finalize();

        /// @brief パスの頭で呼ぶ（スキンの結び付けの覚えを消す）。
        void NewPass() { m_skinBindings.NewPass(); }

        /// @brief item を、値 value で今の描く先に描く（描く先の形式は context の今の描く先から取る）。
        /// @param depthStencil 深度の種類（番号の的は ReadWrite、深度の無い印の的は Disabled）
        /// @return リングが溢れたか、物の表を書けなかったフレームなら false（その要求から後は描かないこと。Error は UploadRing が出す）。作れない PSO の要求は
        ///         描かずに true
        [[nodiscard]] bool Draw(RenderContext& context, const RenderItem& item, std::uint32_t value, DepthStencilStateType depthStencil);

        /// @brief 1 つの要求を描くのに、リングから切り出す大きさの見積もり（MaterialCB と、スキンの要求で、前に描いた要求と骨の行が違えば SkinCB 丸ごと。
        ///        境界に切り上げた量。SkinnedDrawBindings::BindItem と同じ数え方。物の番号の b1 はルート定数なので数えない）。
        /// @param previousItem 同じパスで、この要求の前に描く要求（無ければ nullptr）
        [[nodiscard]] static std::uint64_t EstimateRingBytes(const RenderItem& item, const RenderItem* previousItem);

        /// @brief パスで 1 回だけ切り出す大きさの見積もり（スキンの要求のモーフの 0 の差分）。
        [[nodiscard]] static std::uint64_t EstimatePassRingBytes();

    private:
        std::shared_ptr<Shader> m_shader;               ///< 標準の EditorPick シェーダー（RenderSystem と共有する。PSO の鍵が指す）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用
        const Texture* m_whiteTexture = nullptr;        ///< 借用（基本色のテクスチャの無い Material に置く 1×1 の白）
        ConstantBuffer<MaterialCB> m_materialConstants; ///< b2（要求ごと）
        SkinnedDrawBindings m_skinBindings;             ///< スキンの要求のスロット 2・3 と b4
        bool m_hasWarnedNoSkinnedVariant = false;       ///< スキンの版が無い Warn を出したか（1 回）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
