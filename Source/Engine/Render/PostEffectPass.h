#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderGraph.h"
#include "Engine/Render/ShaderConstants.h"

namespace Engine {
    class ComputeShader;
    class GpuBuffer;
    class SceneTargetPass;
    class Shader;
    class Texture;

    /// @brief 場面の的（SceneTargetPass）にブルーム、出口の色（露出と出口の曲線と sRGB への直し、ディザ）、FXAA を掛けて、出力（Release は裏のバッファ、Debug のメインの視点は最後の的、編集用の視点は編集用の的。8c-1、8c-2）へ出すパス。TransparentPass の後
    ///        （P-3 の ParticlePass と、7c-2 の AmbientOcclusionPass の後。遮蔽（AO）を掛けた後の場面の色を合成する）、T-2 の SpritePass の前に置く（画面の 2D の四角（UI）とデバッグの線は効果の後の出力に、ImGui は本物の裏のバッファに描くので、光らず、
    ///        ディザと FXAA も掛からない）。AddStandardRenderPasses が、SceneTargetPass と組で足す。
    /// @note  SceneTargetPass::FindActiveTarget が的を返すフレーム（9e1 からは、的を作れたフレームはいつも）だけ描き、返さないフレームは D3D12 を 1 回も呼ばない。
    ///        ブルーム（on のとき）: 抽出（場面の色を 4 回読んで平均し、RGB の最大に露出を掛けた明るさが閾値を超えた分だけを 1/2 の大きさの 0 段へ）→ 縮小（1 段ごとに半分。
    ///        kBloomLevelCount 段まで）→ 拡大（小さい段を 3 × 3 のテントで読み、1 つ大きい段へ加算で足す）。
    ///        合成（毎回）: （場面の色 + 0 段 × 強さ）× 露出 → 出口の曲線（ToneMappingMode）→ sRGB への直し → 彩度 → 粒 → ガンマ（既定の値でないとき）→ ディザ（on のとき）を、FXAA が off なら出力（裏のバッファか、Debug の最後の的か編集用の的。8c-1、8c-2）へ、
    ///        on なら 8 ビットの中間の的（Rgba8Unorm）へ出す。FXAA（on のとき）: 中間の的を FxaaPS で読み、縁のぎざぎざを和らげて出力へ出す。
    ///        場面の色は線形の値（光の量）で、sRGB への直しは合成の 1 か所（9e1。FW11 はガンマのまま計算していた）。
    ///        D3D11 では、描く先から外してから入力に置き直していた（同じ資源を描く先と入力に同時に置くと、ランタイムが外して警告する）。D3D12 では、段を描く前に
    ///        読む側を PIXEL_SHADER_RESOURCE へ、描く側を RENDER_TARGET へ遷移させ（ResourceStateTracker）、RenderContext::BindTarget が 2 つを 1 回の
    ///        ResourceBarrier で出してから描く先に置く。テクスチャの番号 5 と 6 には、読む的の枡の番号を置く（読む Draw の前に、読む状態へのバリアを出す）。
    ///        終わりの描く先は出力。このフレームで読んだ的は PIXEL_SHADER_RESOURCE で終わるが、休む状態は決めない（描かなかった段は前の状態のまま。
    ///        読む側はいつも Tracker で遷移させる）。
    ///        PSO は描くたびに鍵（シェーダーと、今の描く先の形式と、ブレンド）で引く（シェーダーの読み直しで版が進むため）。全画面の三角形は入力レイアウトを持たず、
    ///        頂点バッファを置かずに 3 頂点を描く。深度は ReadOnly（深度の無い段は、PSO の DSVFormat が UNKNOWN で深度を使わない）。
    ///        段は出力の大きさ（RenderSystem::GetOutputWidth。8c-1）から作り、OnResize で作り直す（失敗したら Warn を 1 回だけ出し、作り直せるまでブルームの強さ 0 で合成する）。
    ///        中間の的も出力と同じ大きさで作り（FXAA が off でも持つ）、OnResize で作り直す（失敗したら別の Warn を 1 回だけ出し、作り直せるまで
    ///        FXAA を飛ばして、合成を出力へ直に出す）。
    ///        多重サンプル（MSAA。9aa）の場面は、頭で SceneTargetPass::ResolveColor が 1 サンプルの色の的へ解決し、ブルームと合成はその的を読む（1 サンプルの場面は、
    ///        場面の的をそのまま読む）。効果が全部 off でも合成を描いて出力へ出す（ブルームの強さ 0。露出 1、切るだけの出口と sRGB への直しは掛かる。9e1）。
    ///        Initialize の終わりに、借りた SceneTargetPass に対の印を知らせる（SetPostEffectPassAvailable）。
    ///        RenderSystem::IsRenderGraphEnabled が真のフレームは、ブルームと合成と FXAA を Render Graph（RenderGraph。Backlog 16）のパスとして宣言し、
    ///        グラフが寿命と依存を出して誤りを見つけ、宣言から決めた遷移のバリアを出してから描く（シェーダー・定数・的・GPU の区切りの名前は今の道と同じ）。
    ///        グラフの組み立てで誤りを見つけたら、Error を 1 回だけ出し、そのフレームは今の道で描く。メインの視点のグラフの様子は RenderSystem::GetRenderGraphSnapshot に写す。
    ///        段と中間の的は、視点の番号ごとに 1 組（8c-2。メインの視点の組は Initialize で、編集用の視点（Debug の Scene の窓）の組は最初の
    ///        OnResize(RenderViewId::Editor, …) で作る。Release では編集用の組を作らない）。Draw は、RenderContext の今の視点（m_viewFrame.m_id）の組を使い、
    ///        定数（b6）も Draw のたびにリングに書く（編集用の視点を描くフレームは、視点ごとに 1 回ずつ）。
    ///        自動の露出（9e5c。on の視点だけ）: 解決の後、ブルームと合成の前に、計算シェーダーを 2 回流す（AutoExposureCellsCS で 64 × 36 の枠ごとの
    ///        明るさの log2 の平均、AutoExposureAdaptCS で全体の平均から目標の倍率を出して、今の倍率を近づける。AutoExposure.h）。倍率は視点ごとの値の
    ///        バッファ（GpuBuffer。0 番）に持ち、ブルームの抽出と合成が手の露出に掛ける（PostEffectExposure.hlsli）。off の視点はバッファに触れず、
    ///        今の絵とビットまで同じ。on にした最初のフレームと、前のフレームにその視点を描かなかったフレームは、すぐ合わせる。
    ///        MSAA の解決（MsaaResolvePS）の重みは、手の露出だけで決める（解決は測る前なので、自動の倍率を読まない）。
    ///        夜の青み（9e5c。強さが 0 でない視点だけ）は、合成が露出の前の色に掛ける（PostEffectExposure.hlsli の ApplyNightTintPS）。
    class PostEffectPass final : public IRenderPass {
    public:
        /// @brief ブルームの段の数（0 段は場面の 1/2 の大きさで、1 段ごとに半分）。
        static constexpr std::size_t kBloomLevelCount = 5;

        /// @param sceneTargetPass 場面の的を持つパス（借用。同じ RenderSystem に、このパスより前に足す。RenderSystem はパスを逆の順に終える）
        explicit PostEffectPass(SceneTargetPass& sceneTargetPass);
        ~PostEffectPass() override;
        PostEffectPass(const PostEffectPass&) = delete;
        PostEffectPass& operator=(const PostEffectPass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize(RenderViewId view, int width, int height) override;
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"PostEffectPass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }

        /// @brief ブルームの段（テストの確かめ用の借用。既定はメインの視点の物）。
        [[nodiscard]] const RenderTarget& GetBloomLevel(std::size_t index, RenderViewId view = RenderViewId::Main) const { return m_viewTargets[static_cast<std::size_t>(view)].m_bloomLevels[index]; }

        /// @brief 自動の露出の値のバッファ（0 番が今の倍率、1 番が平均の明るさ。Debug の窓の表示とテストの確かめ用の借用。作れていなければ nullptr。9e5c）。
        [[nodiscard]] const GpuBuffer* GetAutoExposureValues(RenderViewId view = RenderViewId::Main) const;

        /// @brief FXAA の中間の的（テストの確かめ用の借用。既定はメインの視点の物）。
        [[nodiscard]] const RenderTarget& GetFxaaTarget(RenderViewId view = RenderViewId::Main) const { return m_viewTargets[static_cast<std::size_t>(view)].m_fxaaTarget; }

    private:
        /// @brief 視点 1 つ分の的（8c-2）。
        struct ViewTargets {
            std::array<RenderTarget, kBloomLevelCount> m_bloomLevels; ///< ブルームの段（Rgba16Float、深度なし）
            RenderTarget m_fxaaTarget;                                ///< FXAA の中間の的（Rgba8Unorm、深度なし、その視点の出力と同じ大きさ。合成が 8 ビットに丸める所で、
                                                                      ///< ディザの 1 段（1/255）はこの形式に頼る。形式を変えたらディザも直す）
            bool m_hasWarnedResizeFailure = false;                    ///< 段の作り直しの失敗を Warn で知らせたか（作り直せたら消す）
            std::unique_ptr<GpuBuffer> m_autoExposureCells;           ///< 自動の露出の枠ごとの明るさの log2 の平均（float × kAutoExposureCellCount。UAV。9e5c）
            std::unique_ptr<GpuBuffer> m_autoExposureValues;          ///< 自動の露出の値（float × kAutoExposureValueCount。0 番が今の倍率。UAV。フレームをまたいで持つ）
            std::uint64_t m_lastAutoExposureFrame = 0;                ///< 最後に自動の露出を合わせたフレームの番号（Time::GetFrameCount）
            bool m_hasAutoExposureHistory = false;                    ///< 前のフレームの倍率から近づけてよいか（off にしたら消す）
            bool m_hasWarnedFxaaTargetFailure = false;                ///< 中間の的の作り直しの失敗を Warn で知らせたか（作り直せたら消す）
        };

        /// @brief view の視点の段を、出力の大きさ（width × height）から作る（作ってあれば作り直す）。全部できたら true。
        [[nodiscard]] bool CreateBloomLevels(RenderViewId view, int width, int height);

        /// @brief view の視点の FXAA の中間の的を、出力の大きさ（width × height）で作る（作ってあれば作り直す。まだ無いか、前の失敗の後は Create で作る）。できたら true。
        [[nodiscard]] bool CreateFxaaTarget(RenderViewId view, int width, int height);

        /// @brief 自動の露出の 2 回の計算を流す（sceneColor を測り、targets の値のバッファの倍率を合わせる。9e5c）。終わりに、値のバッファは
        ///        PIXEL_SHADER_RESOURCE、枠の列は COMMON（流せなかったときも同じ。値のバッファは前の倍率のまま読まれる）。
        void DispatchAutoExposure(RenderContext& context, ViewTargets& targets, RenderTarget& sceneColor, const PostEffectSettings& settings) const;

        /// @brief targets の全部の段ができているか。
        [[nodiscard]] static bool HasAllBloomLevels(const ViewTargets& targets);

        /// @brief source（色の的）を読む状態へ遷移させ、target を描く先に置き（2 つの遷移は 1 回で出る）、番号 5 に source を置いて全画面の三角形を描く。
        void DrawToLevel(RenderContext& context, const Shader& shader, BlendStateType blend, RenderTarget& target, RenderTarget& source) const;

        /// @brief 今の描く先に、shader の全画面の三角形を描く（PSO を鍵で引いて置き、3 頂点を描く）。テクスチャの番号（5、6）は呼ぶ側が置く。
        void DrawFullScreen(RenderContext& context, const Shader& shader, BlendStateType blend) const;

        /// @brief 合成の 1 回（描く先を中間の的か出力に置き、番号 5・6 に場面の色と 0 段（ブルームを描かないフレームは白）を置いて描く）。遷移は呼ぶ側が済ませる。
        void DrawComposite(RenderContext& context, ViewTargets& targets, RenderTarget& sceneColor, bool shouldDrawBloom, bool shouldDrawFxaa) const;

        /// @brief FXAA の 1 回（描く先を出力に置き、番号 5 に中間の的を置いて描く）。遷移は呼ぶ側が済ませる。
        void DrawFxaa(RenderContext& context, ViewTargets& targets) const;

        /// @brief ブルームと合成と FXAA を、Render Graph のパスとして宣言して描く（Backlog 16）。組み立てで誤りを見つけたら何も記録せずに false。
        [[nodiscard]] bool DrawWithGraph(RenderContext& context, ViewTargets& targets, RenderTarget& sceneColor, bool shouldDrawBloom, bool shouldDrawFxaa);

        SceneTargetPass* m_sceneTargetPass = nullptr;                                         ///< 借用（場面の的と、切り替えるかの答え）
        GraphicsDevice* m_device = nullptr;                                                   ///< 借用（OnResize で段と中間の的を作り直すのに使う）
        std::array<ViewTargets, static_cast<std::size_t>(RenderViewId::Count)> m_viewTargets; ///< 視点ごとの段と中間の的（番号は RenderViewId。編集用の視点の組は、最初の OnResize で作る）
        ConstantBuffer<PostEffectCB> m_constants;                                             ///< b6（ブルームとトーンマップとディザの値。Draw のたびにリングに書く）
        std::shared_ptr<Shader> m_prefilterShader;                                            ///< 標準の BloomPrefilter（RenderSystem と共有する）
        std::shared_ptr<Shader> m_downsampleShader;                                           ///< 標準の BloomDownsample
        std::shared_ptr<Shader> m_upsampleShader;                                             ///< 標準の BloomUpsample
        std::shared_ptr<Shader> m_compositeShader;                                            ///< 標準の PostEffectComposite
        std::shared_ptr<Shader> m_fxaaShader;                                                 ///< 標準の Fxaa
        std::shared_ptr<ComputeShader> m_autoExposureCellsShader;                             ///< 自動の露出の枠ごとの計算（AutoExposureCellsCS。9e5c）
        std::shared_ptr<ComputeShader> m_autoExposureAdaptShader;                             ///< 自動の露出の全体の計算と合わせる式（AutoExposureAdaptCS）
        PipelineStateCache* m_pipelineStates = nullptr;                                       ///< 借用（RenderSystem が持ち、パスより後に手放す）
        const Texture* m_whiteTexture = nullptr;                                              ///< 借用（RenderSystem の 1×1 の白。ブルームを描かないフレームに番号 6 へ置く。場面の色を置くと inf × 0 が NaN になる）
        RenderSystem* m_renderSystem = nullptr;                                               ///< 借用（Render Graph を使うかと、窓に出す様子と、途中の的の表示の頼み。Backlog 16）
        RenderGraph m_graph;                                                                  ///< Draw のたびに組み立て直す Render Graph（Backlog 16）
        bool m_hasReportedGraphError = false;                                                 ///< グラフの誤りを Error で知らせたか（1 回だけ出す）
    };
} // namespace Engine
