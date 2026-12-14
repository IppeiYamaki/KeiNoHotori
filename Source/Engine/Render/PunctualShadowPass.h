#pragma once

#include <array>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Render/ShadowItemDrawer.h"

namespace Engine {
    /// @brief 点光源とスポットの影の絵（枠を 4 × 4 に並べた深度のアトラス）を描くパス。ShadowPass の後、OpaquePass の前に登録する（9 の段の 9e5b）。
    /// @note  RenderSystem::Draw が、影を落とす光に配った今の視点の枠（RenderViewFrame::m_punctualShadows）ごとに、不透明の列の影を落とす要求を、光から見た深度で
    ///        アトラスの枠へ描く（ShadowItemDrawer。平行光源の段の影と同じ描き方）。草木など、影を落とす追加の描き手（RenderSystem::AddShadowCasterDrawer）も、
    ///        枠ごとに呼ぶ（9e5b の問 22 の 2 の A）。平行光源の影がレイのフレームでも描く（問 9 の A）。パストレースの視点では描かない（問 22 の 3 の A）。
    ///        描く前に影の深度を DEPTH_WRITE へ、描いた後に PIXEL_SHADER_RESOURCE へ遷移させる。読む側は、LightCB の g_punctualShadowMapIndex の枡の番号で読む
    ///        （テクスチャの番号は使わない）。枠が 0 個の視点は、何も描かず、遷移もしない（光の記録の影の番号が全部「無い」なので、シェーダーは読まない）。
    ///        Initialize で RenderSystem に、パスがあることを知らせる（SetPunctualShadowPassAvailable。Finalize で取り消す）。
    class PunctualShadowPass final : public IRenderPass {
    public:
        PunctualShadowPass() = default;
        ~PunctualShadowPass() override;
        PunctualShadowPass(const PunctualShadowPass&) = delete;
        PunctualShadowPass& operator=(const PunctualShadowPass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {} // 影の絵の大きさは画面によらない
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"PunctualShadowPass"; }
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }                           ///< 編集用の視点にも描く（その視点の枠で。ShadowPass と同じ）
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; }                         ///< パストレースの視点では描かない
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Shadow; } ///< 影の束（ワーカーが記録する）

        /// @brief 影の絵（深度だけの的。kPunctualShadowAtlasSize の正方形。テストと Debug の確かめ用の借用）。
        [[nodiscard]] const RenderTarget& GetShadowMap() const { return m_shadowMap; }

    private:
        RenderTarget m_shadowMap;                                                                    ///< 影の絵（Depth32Float。枠 i は、左上から (i % 4, i / 4) の 1/4 × 1/4）
        std::array<ConstantBuffer<ShadowCasterCB>, kMaxPunctualShadowTiles> m_shadowCasterConstants; ///< 枠ごとの、ワールド → 光のクリップ空間（b5。Draw のたびに書く）
        ShadowItemDrawer m_itemDrawer;                                                               ///< 物の表の要求の、影を落とす物を描く部品
        RenderSystem* m_renderSystem = nullptr;                                                      ///< 借用（Finalize で SetPunctualShadowPassAvailable を取り消す）
    };
} // namespace Engine
