#pragma once

#include <memory>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/ShaderConstants.h"

namespace Engine {
    class AtmosphereTables;
    class PipelineStateCache;
    class Shader;
    struct LightData;
    struct RenderView;
    struct SkySettings;

    /// @brief 空の値（SkyCB）のうち、視点によらない欄（太陽の向き、露出、太陽の円の値。大気の表の欄は AtmosphereTables::ApplyToSkyConstants が足す）を、空の設定と光から作る（9e1c。
    ///        空のパスと環境の光が同じ式を使う）。画素ごとに要らない値は、ここで前もって計算する（光の色の負の成分は 0 にする）。
    ///        視点の逆行列（g_skyInverseViewProjection）は書かない（空のパスが視点ごとに書く）。逆行列を残して欄だけを書くので、値で返さずに
    ///        渡された SkyCB に書く（CPP-CON-009 から外れる理由。outConstants のほかの欄は読まない）。
    void MakeSkyEnvironmentConstants(const SkySettings& sky, const LightData& light, SkyCB& outConstants);
    /// @brief ビューの回転と投影の逆行列（空の視線の向きを作る行列。空のパスと大気の霞の表が同じ物を使う。9e2w の a③）。
    /// @return 逆行列が作れれば true（投影が壊れたカメラでは false で、outInverse は変えない）
    [[nodiscard]] bool TryMakeSkyInverseViewProjection(const RenderView& view, Matrix& outInverse);
    /// @brief 2 つの空の値の、環境の光に効く欄（太陽の向き、露出と、表を読める印と表の版、月の散乱の向きと倍率、雲の層の番号・量・高さ・大きさ・厚さ。9e2w の a③・a④・a⑥・b④。雲のずれは比べない）が、ビットで同じか（環境の光を作り直すかを決める。9e1c）。
    /// @note  視点の逆行列と、太陽の円にだけ効く 4 つ（g_skyKmESun、g_skySunPhaseExponent、g_skySunColor、g_skySunConvergence）、星・月の円盤・暗い所の下限は比べない。環境の光を作る計算シェーダーは、
    ///        Sky.hlsli の 1 引数の EvaluateSkyRadiance（空と地面と月の散乱。太陽の円、星、月の円盤は入れない）だけを呼び、これらを読まないので、光の色か強さ、太陽の大きさか
    ///        集まりだけが変わったフレームは、同じとして作り直さない。大気の厚さ、色味、地面の色、散乱の倍率、地面と視点の半径は、変わると表を作り直して版が増えるので、版の比べで追う。
    ///        1 引数の EvaluateSkyRadiance が読む欄を変えたら、この比べも合わせる（合わせないと、空が変わっても古い環境の光が残る）。
    [[nodiscard]] bool IsSameSkyEnvironment(const SkyCB& a, const SkyCB& b);
    /// @brief 雲の層のずれに、視点の水平の位置（km）を足す（模様は地面に対して止まっている。模様の幅で巻き戻す。雲の量が 0 なら何もしない。9e2w の b②）。
    ///        空のパスと、空を反射に読む水のパス（9e2w の c③）が使う。
    void ApplySkyCloudCameraOffset(const RenderView& view, SkyCB& constants);
    /// @brief 体積の雲の欄（種類、厚み、視点と風の水平のずれ）を書く（空のパスだけが使う。水の反射・地面の影・環境の光は 2D の層のまま）。
    ///        使えない GPU、体積の雲が off、雲の量が 0 のときは何も書かない（欄は 0 のままで、体積の雲なしの SkyPS（2D の層）で描く）。
    /// @param isAllowed 体積の雲を使ってよい GPU か（内蔵の GPU では false）
    void ApplyVolumetricCloudConstants(const RenderView& view, bool isAllowed, SkyCB& constants);

    /// @brief 手続きの空を、不透明の物を描いた後の、何も描かれていない画素（深度が消したときの 1 のまま）に描くパス。OpaquePass の後、OutlinePass の前に置く
    ///        （標準のパスの並びと理由は StandardRenderPasses.h）。
    /// @note  今の視点（RenderContext::GetView）の空（RenderView::m_sky）が off のフレームは、D3D12 を 1 回も呼ばない（背景は消す色の 1 色のまま）。
    ///        on のフレームは、SkyCB（b7）を UploadRing に書いてルート CBV に置き、全画面の三角形（SkyVS。入力レイアウトなし、z = w の遠い面）を、
    ///        表を描き（CullBack）、深度を比べるだけ（ReadOnly。LESS_EQUAL で比べ、書かない）、混ぜない（Opaque）PSO で描く。描く先と Viewport は、
    ///        前のパスが置いた物（場面の的か出力）のままで、PSO の鍵の形式も今の描く先から取る。状態は PSO に焼いてあるので、D3D11 のように
    ///        描いた後に深度を既定へ戻すことは無い（後のパスは自分の PSO を置く）。空は深度を書かないので、後の輪郭線、透明の物、粒は空の上に混ざる。
    ///        空の値は SkySettings（SkyComponent の値）から、太陽の向き（−光の向き。SkyComponent の太陽の向きの口が on ならそれを優先する）と色は RenderFrame::m_light から作り、画素ごとに要らない値は
    ///        ここで前もって計算する（光の色の負の成分は 0 にする）。1 を超える値は切らない（場面の的ならブルームに入る）。
    ///        ビューの回転と投影の逆行列が作れないカメラ（投影が壊れている）では描かない。PSO は RenderSystem の起動時の表が作る（出力（裏のバッファと同じ形式）と場面の的の 2 組）。
    class SkyPass final : public IRenderPass {
    public:
        SkyPass() = default;
        ~SkyPass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        SkyPass(const SkyPass&) = delete;
        SkyPass& operator=(const SkyPass&) = delete;

        /// @brief 標準の Sky シェーダーと PSO の表を借りる（PSO は RenderSystem の起動時の表で作ってある）。体積の雲を使える GPU では、体積の雲の版（SkyVolumetric）も借りる
        ///        （その PSO は、体積の雲を描く初めてのフレームに作る）。
        /// @return 成功したら true（シェーダーが無ければ Error を出して false）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        /// @brief 体積の雲を頼まれても 2D の層で描く GPU（内蔵の GPU）なら、Info を 1 回出す。
        void PrepareFrame(const RenderFrame& frame) override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"SkyPass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では描かない（PT0）
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; } ///< 場面の束（7d の ③）

    private:
        std::shared_ptr<Shader> m_shader;               ///< 標準の Sky のシェーダー（体積の雲なし。RenderSystem と共有する。PSO の鍵が指す）
        std::shared_ptr<Shader> m_volumetricShader;     ///< 標準の SkyVolumetric のシェーダー（体積の雲の欄が 0 でないフレームだけ使う。内蔵の GPU では借りない。9e2w の d6）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem が持つ。パスを終えた後に手放す）
        const AtmosphereTables* m_atmosphereTables = nullptr; ///< 借用（RenderSystem が持つ。表の番号を SkyCB に書く。9e2w の a③）
        ConstantBuffer<SkyCB> m_constants;              ///< b7（空が on の視点の Draw のたびに、リングに書く。8c-2）
        bool m_isVolumetricCloudAllowed = false;        ///< 体積の雲を描いてよい GPU か（内蔵の GPU では false）
        bool m_hasNotifiedVolumetricFallback = false;   ///< 2D の層で描く事を Info で知らせたか
    };
} // namespace Engine
