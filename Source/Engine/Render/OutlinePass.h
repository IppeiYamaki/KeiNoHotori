#pragma once

#include <memory>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Render/SkinnedDrawBindings.h"

namespace Engine {
    class PipelineStateCache;
    class Shader;

    /// @brief 輪郭線の Material（Material::ShouldDrawOutline）を、法線の向きに押し出した殻として、表を消して描くパス。
    ///        SkyPass の後、TransparentPass の前に置く（輪郭線が空の上に、透明の物が輪郭線の上に混ざるように。標準のパスの並びと理由は StandardRenderPasses.h）。
    /// @note  描くのは不透明の列（RenderQueue::GetOpaqueItems）だけ（混ぜて描く Material は深度を書かないので、殻の裏がシルエットの内側に見えてしまう）。
    ///        輪郭線を描く要求が無ければ、D3D12 を 1 回も呼ばず、リングも使わない。
    ///        PSO は、表を消して殻の裏の面だけを描き（CullFront）、深度を LESS_EQUAL で比べて書き（ReadWrite。後の透明の物が輪郭線の奥で隠れるように）、
    ///        色の A で後ろと混ぜる（AlphaBlend）。描く先は前のパスが置いた物（場面の的か出力）のままで、鍵の形式も今の描く先から取る。
    ///        PSO は RenderSystem の起動時の表が作る（静的とスキンの版。出力（裏のバッファと同じ形式）と場面の的の 2 組）。テクスチャは読まない（OutlinePS は輪郭線の色をそのまま出す）。
    ///        頂点の入力は、スロット 0（頂点。Mesh::Bind）、スロット 1（頂点ごとの輪郭線の倍率。Mesh::BindOutlineScales）、スロット 4（輪郭線の平均した法線。
    ///        Mesh::BindOutlineNormals）で、(Mesh, スキンか) が変わるたびに 3 つを一緒に置く。倍率を持たない Mesh のスロット 1 には、Draw の頭でリングに 1 つ書いた
    ///        1.0 を、ストライド 0 で置く（全部の頂点が同じ 1.0 を読む。D3D11 の 4 バイトの IMMUTABLE のバッファの代わりで、SkinnedDrawBindings の 0 の差分と同じ形）。
    ///        押し出す向きを頂点の法線と平均した法線のどちらにするかは、Material が変わるたびに OutlineCB（b3）に書く印で、シェーダーが選ぶ
    ///        （Material::IsOutlineAveragedNormalsEnabled）。
    ///        スキンの要求（RenderItem::m_skinRows が空でない）は、Outline のスキンの版（OutlineSkinnedVS。PSO の鍵の m_isSkinned）で描き、スロット 2・3 と b4 は
    ///        SkinnedDrawBindings で置く。版が無ければ Warn を 1 回出し、スキンせずに描く（FW11 と同じ）。
    ///        メッシュシェーダーの要求（Material::GetOutlineTechnique が MeshShader。7b）は、GPU がメッシュシェーダーを使え（GraphicsDevice::IsMeshShaderSupported）、
    ///        Shader に版（OutlineMS。スキンの要求は OutlineSkinnedMS）があり、Mesh がメッシュレットの物（Mesh::FindMeshletResources）を持つときだけ、PSO の鍵の
    ///        m_isMeshShader で描く: 入力アセンブラーのスロットを置かず、Mesh の生の SRV の枡の番号とサブメッシュのメッシュレットの範囲を MeshletCB（b10）に要求ごとに書き、
    ///        DispatchMesh(メッシュレットの数, 1, 1) で、グループ 1 つがメッシュレット 1 つの頂点と三角形を出す（絵は頂点シェーダーと同じ式）。GPU が使えなければ、
    ///        Warn を 1 回出して頂点シェーダーで描く（版かメッシュレットが無い要求も頂点シェーダー）。1 回の Draw の中で、頂点シェーダーの要求と混ざってよい。
    ///        D3D11 のように、終わりに状態を既定へ戻したり、スロット 1・4（と 2・3）を外したりすることは無い（状態は PSO の中にあり、後のパスは自分の PSO を置く。
    ///        後の PSO の入力レイアウトが読まないスロットは見られない）。
    class OutlinePass final : public IRenderPass {
    public:
        OutlinePass() = default;
        ~OutlinePass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        OutlinePass(const OutlinePass&) = delete;
        OutlinePass& operator=(const OutlinePass&) = delete;

        /// @brief 標準の Outline シェーダーと PSO の表を借りる（PSO は RenderSystem の起動時の表で作ってある）。
        /// @return 成功したら true（シェーダーが無ければ Error を出して false）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"OutlinePass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では描かない（PT0）
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; } ///< 場面の束（7d の ③）

    private:
        ConstantBuffer<OutlineCB> m_outlineConstants;   ///< Material ごとの輪郭線の色と太さと、平均した法線の印（b3。Material が変わったら書く）
        ConstantBuffer<MeshletCB> m_meshletConstants;   ///< メッシュシェーダーの要求ごとの、Mesh の生の SRV の番号とメッシュレットの範囲（b10。7b）
        SkinnedDrawBindings m_skinBindings;             ///< スキンの要求のスロット 2・3 と b4（このパスで置いた物の覚え）
        std::shared_ptr<Shader> m_shader;               ///< 標準の Outline シェーダー（RenderSystem と共有する。PSO の鍵が指す）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem が持つ。パスを終えた後に手放す）
        bool m_hasWarnedNoSkinnedVariant = false;       ///< Outline にスキンの版が無いときの Warn を出したか（このパスで 1 回）
        bool m_hasWarnedMeshShaderUnsupported = false;  ///< メッシュシェーダーの輪郭線を頼まれたが GPU が対応していない Warn を出したか（このパスで 1 回）
        bool m_hasWarnedTooManyMeshlets = false;        ///< サブメッシュのメッシュレットが DispatchMesh の上限を超えた Warn を出したか（このパスで 1 回）
    };
} // namespace Engine
