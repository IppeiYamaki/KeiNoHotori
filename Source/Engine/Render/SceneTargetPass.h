#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/RenderFrame.h"

namespace Engine {
    class PipelineStateCache;
    class Shader;

    /// @brief ポストエフェクトの「場面の的」（Rgba16Float + D24S8。視点の出力と同じ大きさ）を視点ごとに持ち、場面を描く先をいつもそこへ切り替えるパス（場面の物は
    ///        線形の HDR の的に描き、出口（露出、出口の曲線、sRGB への直し）は合成の 1 か所。9e1。前は効果が on か多重サンプル（MSAA）のフレームだけだった）。ShadowPass の後、OpaquePass の前に置く（AddStandardRenderPasses が、対の PostEffectPass と組で足す）。
    /// @note  Draw は、的を描く状態へ遷移させて描く先に置き（RenderContext::BindTarget）、消すだけ（RenderView のクリア色、深度 1、ステンシル 0）。
    ///        的の色の資源は、作ったときの消す色を最適な消す値として持つので（違う色で消すと #820）、RenderView のクリア色が変わったフレーム（背景の色を
    ///        変えたとき）だけ、Draw の頭で的を作り直す（古い資源と枡は遅延で手放す。このフレームでは、まだ誰も的を使っていない）。背景の色を毎フレーム
    ///        変えると毎フレーム作り直す（1920 × 1080 で約 25 MB。多重サンプルの 4x なら約 100 MB。遅延解放の分も合わせると、その数倍）ので重い。
    ///        後ろの OpaquePass〜TransparentPass は描く先を置かないので、そのまま的に描く（PSO の鍵の形式とサンプルの数も RenderContext の今の描く先から取る）。
    ///        ShadowPass の後に置くのは、ShadowPass が影を描いた後に出力へ戻すため。
    ///        切り替えるのは FindActiveTarget が的を返すフレーム（対の PostEffectPass がある、的ができている、的の大きさが出力の大きさ（RenderContext::m_outputWidth / m_outputHeight。
    ///        Debug のメインの視点は最後の的、編集用の視点は編集用の的）と同じ）。効果と MSAA の有無は見ない（9e1）。編集用の視点は、Scene の窓の上の帯の「ポストエフェクト」を
    ///        外すと効果が全部 off になり、合成は露出 1・切るだけの出口で出す。返さないフレーム（的を作れなかったとき。作り直しの Warn は OnResize などが出す）は D3D12 を
    ///        1 回も呼ばず、場面は出力へ直に描く。PostEffectPass と AmbientOcclusionPass も同じ関数で、同じフレームの同じ値から同じ答えを得る（フレームをまたぐ状態は持たない）。
    ///        多重サンプル（9aa）: サンプルの数は RenderSystem::GetMsaaSampleCount（Initialize で読み、変わったら OnMsaaSampleCountChanged で受けて的を作り直す。どの視点も同じ数）。
    ///        2 以上なら、描く的を多重サンプルで作り、読む側のために 1 サンプルの的を 2 つ持つ（色の Rgba16Float と、深度の D24S8）。読む側は、多重サンプルの的を直に読まず、
    ///        ResolveColor（PostEffectPass。画面に出る色に合わせて平均する自作の解決。MsaaResolvePS）と ResolveDepth（AmbientOcclusionPass など、深度を読むパス。サンプル 0 を写す。MsaaDepthResolvePS）で
    ///        1 サンプルの的にしてから読む（1 サンプルの絵では、どちらも描く的をそのまま返し、D3D12 を呼ばない）。3 つの的は大きさと作り直しを一緒にする（描く解像度の倍率（8d）を
    ///        足すときも、大きさを決める所は CreateTargets の 1 か所）。
    ///        場面の的に描くフレーム（9e1 からは、的を作れたフレームはいつも）は、場面の深度はこの的の中にあり、出力の深度（Release は BeginFrame で消した裏のバッファの深度、Debug は RenderSystem::Draw が
    ///        前の束で消した最後の的か編集用の的の深度）は 1 のまま（PostEffectPass の後に描く DebugLinePass は深度を書かないので変わらない。Game が足したパスも
    ///        PostEffectPass の後（ImGuiPass の前）に描くので、場面の深度を使えない）。
    ///        場面の的に描くフレームの的の色は、PostEffectPass が読んだ後の PIXEL_SHADER_RESOURCE でフレームを終える（多重サンプルなら、描く的と解決した色の的の両方。
    ///        リングが溢れたフレームは RENDER_TARGET のまま。次のフレームの BindTarget が、どちらからでも RENDER_TARGET にする）。
    ///        的は視点の番号ごとに 1 組（8c-2。描く的と解決の 2 つの的。メインの視点の組は Initialize で、編集用の視点（Debug の Scene の窓）の組は最初の
    ///        OnResize(RenderViewId::Editor, …) で作る。Release では編集用の組を作らない）。Draw、FindActiveTarget、ResolveColor、ResolveDepth は、RenderContext の今の視点
    ///        （m_viewFrame.m_id）の組を使う（消す色と作り直しも、組ごと）。解決の PSO は、どの視点の組も同じ物を使う（解決の的の形式は同じ）。
    class SceneTargetPass final : public IRenderPass {
    public:
        SceneTargetPass() = default;
        ~SceneTargetPass() override;
        SceneTargetPass(const SceneTargetPass&) = delete;
        SceneTargetPass& operator=(const SceneTargetPass&) = delete;

        /// @brief メインの視点の場面の的を、今の出力の大きさ（RenderSystem::GetOutputWidth。8c-1）と多重サンプルの数（RenderSystem::GetMsaaSampleCount。9aa）で作る
        ///        （起動時は OnResize が来ないため）。編集用の視点の組は、最初の OnResize(RenderViewId::Editor, …) で作る（8c-2）。
        /// @return 1 サンプルの的を作れなければ false。多重サンプルの的か解決の PSO を作れなければ、Warn を出して true（作り直せるまで、効果と MSAA を飛ばす。9aa）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;

        /// @brief view の視点の場面の的を新しい大きさで作り直す（描く的はいつも Create で作り、解決の的は大きさだけを変える。まだ無い組（編集用の視点の最初の呼び出し。8c-2）も作る）。
        ///        失敗したら Warn を 1 回だけ出し、次に大きさか背景の色かサンプルの数が変わって作り直せるまで、その視点では的に切り替えない（効果の無い 1 サンプルの絵になる）。
        void OnResize(RenderViewId view, int width, int height) override;

        /// @brief 多重サンプルの数が変わったので、作ってある視点の組を、今の大きさで作り直す（2 以上なら解決の的も作り、1 なら手放す。失敗は OnResize と同じ扱い。9aa）。
        void OnMsaaSampleCountChanged(std::uint32_t sampleCount) override;
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"SceneTargetPass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; } ///< 場面の束の頭（主が記録する。7d の ③）

        /// @brief 対の PostEffectPass があることを知らせる（PostEffectPass が Initialize の終わりに呼ぶ）。
        /// @note  知らせが無ければ、的に切り替えない（場面を的に描いたまま、出力に何も出ないことを防ぐ）。Finalize で消える。
        void SetPostEffectPassAvailable() { m_isPostEffectPassAvailable = true; }

        /// @brief このフレームの、context の視点の場面を描く的（借用。多重サンプルなら多重サンプルの的。PostEffectPass が遷移させるので const でない）。切り替えないフレームは nullptr（CPP-VOC-015）。
        [[nodiscard]] RenderTarget* FindActiveTarget(const RenderContext& context);

        /// @brief context の視点の場面の色を、1 サンプルで読める的にして返す（9aa）。
        /// @param context      記録の束（借用）
        /// @param activeTarget このフレームの FindActiveTarget が返した的（同じ視点の物）
        /// @return activeTarget が 1 サンプルなら activeTarget（何も記録しない）。多重サンプルなら、画面に出る色に合わせて平均して解決した、同じ視点の 1 サンプルの色の的
        ///         （activeTarget の色を PIXEL_SHADER_RESOURCE へ遷移させ、解決の的を描く先に置いて、全画面の三角形を 1 つ描く。GPU のマーカー「MsaaResolve」）
        /// @note  後で描く先は、解決の的のまま（呼ぶ側が置き直す）。番号 5 のテクスチャの番号と、三角形の種類も置き換わる。
        [[nodiscard]] RenderTarget& ResolveColor(RenderContext& context, RenderTarget& activeTarget);

        /// @brief context の視点の場面の深度を、1 サンプルで読める的にして返す（9aa）。
        /// @return activeTarget が 1 サンプルなら activeTarget（何も記録しない）。多重サンプルなら、サンプル 0 を写した、同じ視点の 1 サンプルの深度だけの的
        ///         （activeTarget の深度を PIXEL_SHADER_RESOURCE へ遷移させ、深度の的を描く先に置いて 1 で消し、全画面の三角形を 1 つ描く。GPU のマーカー「MsaaDepthResolve」）。
        ///         同じフレームの 2 回目からは、何も記録せずに同じ的を返す（9e2w の a②。だから、場面の深度を書くパスより後で呼ぶ）
        /// @note  後で描く先は、深度の的のまま（呼ぶ側が置き直す。AmbientOcclusionPass は、AO を掛けるときに場面の的を置き直し、深度を DEPTH_WRITE に戻す）。
        [[nodiscard]] RenderTarget& ResolveDepth(RenderContext& context, RenderTarget& activeTarget);

        /// @brief AO を使えない GPU（RayQuery が無い）でも、多重サンプルの場面の深度の解決の的を作るように頼む（体積の火が深度を読むため。LT12 の
        ///        plan09/final_photo_fire.md の E1）。主のスレッドで、フレームの外で呼ぶ（FireVolumePass::PrepareFrame）。作ってある視点の組は、ここで足す
        ///        （作れなければ Warn を 1 回出し、その視点では ResolveDepth を呼べない。CanResolveDepth が false）。一度頼んだら、Finalize まで作り続ける。
        void RequireDepthResolveTarget();

        /// @brief context の視点で ResolveDepth を呼べるか（activeTarget が 1 サンプルか、その視点の深度の解決の的があるか）。
        [[nodiscard]] bool CanResolveDepth(const RenderContext& context, const RenderTarget& activeTarget) const;

        /// @brief 場面を描く的（テストと Debug の確かめ用の借用。既定はメインの視点の物。編集用の視点の物は、作る前は中身が無い）。
        [[nodiscard]] const RenderTarget& GetSceneTarget(RenderViewId view = RenderViewId::Main) const { return m_viewTargets[static_cast<std::size_t>(view)].m_sceneTarget; }

    private:
        /// @brief 視点 1 つ分の場面の的（8c-2。描く的と、多重サンプルのときの解決の 2 つの的。9aa）。
        struct ViewTarget {
            RenderTarget m_sceneTarget;              ///< 場面を描く的（Rgba16Float + Depth24Stencil8。その視点の出力と同じ大きさ。多重サンプルなら m_sampleCount 個のサンプル）
            RenderTarget m_resolvedColorTarget;      ///< 解決した色の的（Rgba16Float、深度なし、1 サンプル。多重サンプルのときだけ作る。9aa）
            RenderTarget m_resolvedDepthTarget;      ///< 解決した深度の的（色なし、Depth24Stencil8、1 サンプル。多重サンプルのとき、どの GPU でも作る。9aa、9e2w の a②）
            std::array<float, 4> m_clearColor{};     ///< 描く的を作った消す色（最後に作ったときの、その視点の RenderView のクリア色。作り直しの失敗の後に作るときにも使う）
            int m_width = 0;                         ///< 的の幅（最後に作ろうとした大きさ。サンプルの数が変わったときに、この大きさで作り直す。0 はまだ作っていない組）
            int m_height = 0;                        ///< 的の高さ（m_width と同じく、最後に作ろうとした大きさ）
            bool m_hasWarnedCreateFailure = false;   ///< 作り直し（大きさか背景の色かサンプルの数）の失敗を Warn で知らせたか（どれかで作り直せたら消す。FW12-ARC-006）
            bool m_isDepthResolvedThisFrame = false; ///< このフレームに ResolveDepth で深度を解決したか（Draw の頭で消す。途中の的の窓が、古い深度を出さないため。9e1 の a⑤）
        };

        /// @brief view の組の 3 つの的と解決の PSO を、width × height と今のサンプルの数で作る（描く的は、その組の消す色で作り直す。解決の的は CreateResolveTargets、
        ///        PSO は CreateResolvePipelineStates）。全部できたら true（できなかったら、その組の全部を手放して false。呼ぶ側が Warn を出す）。
        ///        的の大きさを決めるのはここだけ（描く解像度の倍率を足すときも、ここを直す）。
        [[nodiscard]] bool CreateTargets(RenderViewId view, int width, int height);

        /// @brief view の組の解決の 2 つの的を width × height で用意する（多重サンプルなら、無ければ作り、あれば大きさだけを変える。1 サンプルなら手放す。深度の的は、
        ///        どの GPU でも作る。9e2w の a②）。できたら true。
        [[nodiscard]] bool CreateResolveTargets(RenderViewId view, int width, int height);

        /// @brief 解決の PSO を作っておく（多重サンプルのときだけ。view の組の解決の的ができた後に呼ぶ。深度の PSO は、深度の的があるときだけ）。作れたら（か、1 サンプルなら）true。
        [[nodiscard]] bool CreateResolvePipelineStates(RenderViewId view);

        std::array<ViewTarget, static_cast<std::size_t>(RenderViewId::Count)> m_viewTargets; ///< 視点ごとの場面の的（番号は RenderViewId。編集用の視点の組は、最初の OnResize で作る）
        GraphicsDevice* m_device = nullptr;                                                  ///< 借用（OnResize で的を作り直すのに使う。Application が所有し、パスより後に解放する）
        PipelineStateCache* m_pipelineStates = nullptr;                                      ///< 借用（解決の PSO を引く。RenderSystem が持ち、パスより後に手放す）
        std::shared_ptr<Shader> m_colorResolveShader;                                        ///< 標準の MsaaResolve（RenderSystem と共有する）
        std::shared_ptr<Shader> m_depthResolveShader;                                        ///< 標準の MsaaDepthResolve
        std::uint32_t m_sampleCount = 1;                                                     ///< 描く的のサンプルの数（RenderSystem::GetMsaaSampleCount。どの視点も同じ。9aa）
        bool m_isPostEffectPassAvailable = false;                                            ///< PostEffectPass が SetPostEffectPassAvailable で知らせたか
        bool m_isDepthResolveRequired = false;                                               ///< AO が無くても深度の解決の的を作るか（RequireDepthResolveTarget。E1）
    };
} // namespace Engine
