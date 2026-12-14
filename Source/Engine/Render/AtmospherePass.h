#pragma once

#include <memory>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/ShaderConstants.h"

namespace Engine {
    class AtmosphereTables;
    class PipelineStateCache;
    class SceneTargetPass;
    class Shader;

    /// @brief 霞（9e2w の a⑤）を、場面の不透明の物に全画面の三角形で掛けるパス。OutlinePass の後、TransparentPass の前に置く（追加の問 13。標準のパスの並びと理由は
    ///        StandardRenderPasses.h）。AddStandardRenderPasses が、SceneTargetPass を借りて足す。
    /// @note  描くのは、メインの視点で、霞を掛けるフレーム（AtmosphereTables::IsHazeActive。空が on で、霞の表を作ってあり、霞の距離の倍率が 0 より大きい）か、
    ///        霧を掛けるフレーム（RenderFrame::m_fog。天気の見た目の w3。霧は霞の後に同じ三角形で掛け、空の画素にも掛ける）で、
    ///        場面の的（SceneTargetPass::FindActiveTarget）があるときだけ。ほかのフレームは D3D12 を 1 回も呼ばず、PSO も作らない（霞の倍率が 0 の絵はビットまで同じ）。
    ///        編集用の視点（Debug の Scene の窓）には描かない（霞の表はメインの視点の錐台で作るため。追加の問 12）。
    ///        描き方: 1. 場面の的の深度をそのまま読む（深度の解決は使わない。多重サンプルなら、シェーダー AtmosphereHazeMs が Texture2DMS のサンプル 0 を直に読む。
    ///        画素ごとに掛ける。追加の問 9・15）、
    ///        2. ビューの回転と投影の逆を SkyCB（b7）の g_skyInverseViewProjection に書いて置き（ほかの欄は 0。空のパスの後なので、空の値は要らない）、
    ///        3. 深度を PIXEL_SHADER_RESOURCE へ遷移させ、場面の的の色だけを描く先に置き（RenderContext::BindTargetColorOnly。1 サンプルの場面は同じ的の深度を読むので、
    ///        DSV を置けない）、番号 5 に深度を置いて、2 つの出力で混ぜる（BlendStateType::DualSourceTransmittance。色 × 透過（RGB）+ 散った光。追加の問 8）全画面の三角形を
    ///        描く（深度は比べない。空の画素はシェーダーが捨てる）、4. 場面の的を深度ごと置き直す（BindTarget。深度は DEPTH_WRITE に戻る）。
    ///        霞の表の番号と距離の倍率と露出は FrameCB（b0）から読む（透明の物と同じ値。追加の問 14）。R の高さの霧は、シェーダーの AddAtmosphereFogTerm（Atmosphere.hlsli）に
    ///        足す（問 9）。
    class AtmospherePass final : public IRenderPass {
    public:
        /// @param sceneTargetPass 場面の的を持つパス（借用。同じ RenderSystem に、このパスより前に足す。RenderSystem はパスを逆の順に終える）
        explicit AtmospherePass(SceneTargetPass& sceneTargetPass);
        ~AtmospherePass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        AtmospherePass(const AtmospherePass&) = delete;
        AtmospherePass& operator=(const AtmospherePass&) = delete;

        /// @brief 標準の AtmosphereHaze のシェーダーと PSO の表と大気の表を借りる（PSO は、霞を掛ける最初のフレームに作る）。
        /// @return 成功したら true（シェーダーが無ければ Error を出して false）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"AtmospherePass"; }
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; } ///< 場面の束（輪郭線と透明の物の間）

    private:
        SceneTargetPass* m_sceneTargetPass = nullptr;         ///< 借用（場面の的と深度）
        std::shared_ptr<Shader> m_shader;                     ///< 標準の AtmosphereHaze（1 サンプルの場面。RenderSystem と共有する）
        std::shared_ptr<Shader> m_multisampleShader;          ///< 標準の AtmosphereHazeMs（多重サンプルの場面。深度のサンプル 0 を直に読む。追加の問 15）
        PipelineStateCache* m_pipelineStates = nullptr;       ///< 借用（RenderSystem が持ち、パスを終えた後に手放す）
        const AtmosphereTables* m_atmosphereTables = nullptr; ///< 借用（RenderSystem が持つ。霞を掛けるフレームかを問う）
        ConstantBuffer<SkyCB> m_constants;                    ///< b7（ビューの回転と投影の逆だけを書く）
    };
} // namespace Engine
