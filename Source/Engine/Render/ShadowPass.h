#pragma once

#include <array>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Render/ShadowItemDrawer.h"

namespace Engine {
    /// @brief 平行光源の影の絵（段ごとの枠を並べた深度のアトラス）を描くパス。OpaquePass の前に登録する。
    /// @note  RenderSystem::Draw が頭で作った、今の視点の段（RenderViewFrame::m_shadowCascades。8c-2）ごとに、不透明の列の影を落とす要求を、光から見た深度で
    ///        アトラスの段の枠へ描く（透明の列の要求は落とさない）。ピクセルシェーダーは切り抜きの Material の物だけに置き（アルファで穴を開ける）、
    ///        ほかの物は PS を置かない PSO（PipelineStateKey::m_isPixelShaderOmitted）で深度だけを描く（D3D11 の PSSetShader(nullptr) の代わり。物の要求の描き方は ShadowItemDrawer。9e5b の b①）。
    ///        段の行列（b5）は、Draw のたびに段の数だけリングに書き（Debug で編集用の視点も描くフレームは、視点ごとに 1 回ずつ。8c-2）、要求ごとには番地を置くだけ。段ごとに Viewport とシザーを段の枠にする
    ///        （D3D12 ではシザーがいつも効き、Viewport を替えてもシザーは替わらない）。
    ///        描く前に影の深度を DEPTH_WRITE へ、描いた後に PIXEL_SHADER_RESOURCE へ遷移させ（ResourceStateTracker。RenderContext::BindTarget と BindBackBuffer が出す）、
    ///        描く先を出力へ戻して、テクスチャの番号 4 に影の絵の SRV の枡の番号を置く（Lit と Toon が s2 の比べるサンプラーで読む。
    ///        RenderSystem::RestoreFrameBindings も RenderContext に覚えた番号で置き直す）。D3D11 と違い、次のフレームの頭で影の絵を外す物は無い
    ///        （描く先に置く前に、遷移で状態を替えるため）。段が 0 個（影を落とす光が無いか、影の距離が近い面より手前）のフレームは、何も描かず、遷移もせず、
    ///        番号 4 も置かない（Lit と Toon は段 0 個なら影の絵を読まない。番号 4 は RenderSystem が Draw の頭に置いた白のまま）。
    ///        レイの影のフレームは、草木の影の絵を重ねる視点（RenderViewFrame::m_isVegetationShadowMapActive）だけ、物の要求を描かずに、影の描き手（草木）だけを
    ///        草木の影の距離の段へ描く（物の影はレイが付ける。T1 の形 M）。ほかのレイの影のフレームは描かない。
    ///        Initialize で RenderSystem に、影のパスがあることを知らせる（SetShadowPassAvailable。Finalize で取り消す）。
    ///        骨でスキンする物（スキンの行のある要求）は、Shadow のスキンの版（ShadowSkinnedVS）で描き、スロット 2・3 と b4 は SkinnedDrawBindings で置く
    ///        （物ごとに段のループの前で 1 回。4 つの段で同じ骨の行を使う）。版が無ければ、休みの姿勢の影にならないように、その要求は描かない（FW11 と同じ）。
    class ShadowPass final : public IRenderPass {
    public:
        ShadowPass() = default;
        ~ShadowPass() override;
        ShadowPass(const ShadowPass&) = delete;
        ShadowPass& operator=(const ShadowPass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {} // 影の絵の大きさは画面によらない
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"ShadowPass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; }                         ///< パストレースの視点では描かない（PT0）
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Shadow; } ///< 影の束（ワーカーが記録する。自分の的だけを遷移させる。7d の ③）

        /// @brief 影の絵（深度だけの的。kShadowAtlasSize の正方形。テストと Debug の確かめ用の借用）。
        [[nodiscard]] const RenderTarget& GetShadowMap() const { return m_shadowMap; }

    private:
        RenderTarget m_shadowMap;                                                               ///< 影の絵（Depth32Float。段 i の枠は、左上から (i % 2, i / 2) の 1/2 × 1/2）
        std::array<ConstantBuffer<ShadowCasterCB>, kMaxShadowCascades> m_shadowCasterConstants; ///< 段ごとの、ワールド → 光のクリップ空間（b5。Draw のたびに書く）
        ShadowItemDrawer m_itemDrawer;                                                          ///< 物の表の要求の、影を落とす物を描く部品（9e5b の b①）
        RenderSystem* m_renderSystem = nullptr;                                                 ///< 借用（Finalize で SetShadowPassAvailable を取り消す）
    };
} // namespace Engine
