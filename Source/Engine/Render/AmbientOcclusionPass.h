#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class PipelineStateCache;
    class SceneTargetPass;
    class Shader;

    /// @brief 遮蔽（AO）の定数（EngineAssets/Shaders/AmbientOcclusion.hlsli の AmbientOcclusionBuffer（b11）と同じ並び。AmbientOcclusionPass の計算の
    ///        ルートシグネチャのルート CBV で、DispatchRays のレイ生成とぼかしの計算シェーダーが読む）。描画の表（ShaderConstants.h の b0〜b9）とは別の
    ///        ルートシグネチャなので、ここに置く（番号は AmbientOcclusionPass.cpp の定数にだけ書く。7c-1 のスキンの計算と同じ決まり。FW12-GPU-001）。
    ///        どちらかを変えたら、同じコミットでもう一方も直す（DX11-CB-001）。
    struct alignas(16) AmbientOcclusionCB {
        Matrix g_aoInverseViewProjection; ///< クリップ空間 → ワールド（画素の深度から位置を作る）
        Matrix g_aoView;                  ///< ワールド → ビュー（ぼかしが、画素のビューの深さを比べるのに使う）
        Vector3 g_aoCameraPosition;       ///< カメラのワールドの位置（復元した法線をカメラの側に向けるのに使う）
        float g_aoRadius = 0.0f;          ///< 光線の長さ（m。PostEffectSettings::m_ambientOcclusionRadius）
        float g_aoStrength = 0.0f;        ///< 暗くする割合（0〜1。ぼかしが lerp(1, 平均, 強さ) で掛ける）
        std::uint32_t g_aoRayCount = 0;   ///< 画素ごとの光線の数（1〜PostEffectSettings::kMaxAmbientOcclusionRayCount）
        std::uint32_t g_aoWidth = 0;      ///< AO の的の大きさ（画素。場面の的と同じ）
        std::uint32_t g_aoHeight = 0;
        float g_aoPixelSizePerDepth = 0.0f;               ///< 深さ 1 の所の 1 画素のワールドの大きさ（原点のずらしに掛ける。FrameCB の g_pixelSizePerDepth と同じ値）
        std::uint32_t g_aoDepthTextureIndex = 0;          ///< 場面の深度の SRV の枡の番号（場面の的の深度か、多重サンプルなら解決した深度の的。NON_PIXEL_SHADER_RESOURCE へ遷移させてから読む）
        std::uint32_t g_aoAccelerationStructureIndex = 0; ///< 場面の TLAS の SRV の枡の番号（RaytracingScene が作った物。テクスチャの番号 7 と同じ値）
        std::uint32_t g_aoOutputTextureIndex = 0;         ///< レイ生成が書く生の AO（R8_UNORM）の UAV の枡の番号
        std::uint32_t g_aoSourceTextureIndex = 0;         ///< ぼかしが読む生の AO の SRV の枡の番号
        std::uint32_t g_aoBlurOutputTextureIndex = 0;     ///< ぼかしが書くぼかした AO の UAV の枡の番号
        float g_aoPad20 = 0.0f;                           ///< パディングの名前は、全部の cbuffer で重ねない（ShaderConstants.h は g_pad19 まで使っている）
        float g_aoPad21 = 0.0f;
    };
    static_assert(sizeof(AmbientOcclusionCB) == 192);

    /// @brief 遮蔽（AO。7c-2）を、DXR の専用のパイプライン（状態オブジェクト、シェーダーテーブル、DispatchRays）で描き、場面の色に掛けるパス。ParticlePass の後、
    ///        PostEffectPass の前に置く（標準のパスの並びと理由は StandardRenderPasses.h）。AddStandardRenderPasses が、SceneTargetPass を借りて足す。
    /// @note  今の視点の AO（RenderViewFrame::m_isAmbientOcclusionActive。RenderSystem::Draw が、その視点の PostEffectSettings::m_isAmbientOcclusionEnabled と、GPU と加速構造から決める。8c-2）が on で、GPU が対応していて（GraphicsDevice::IsRayQuerySupported。専用の
    ///        パイプラインは DXR 1.0 で足りるが、7c-1 の判定をそのまま使う）、場面の的（SceneTargetPass::FindActiveTarget。9e1 からは、作れたフレームはいつも）と、このフレームの場面の TLAS（RenderContext::m_sceneAccelerationStructureSrvIndex。RenderSystem が
    ///        RaytracingScene::Build で作る）があるフレームだけ描く。ほかのフレームは D3D12 を 1 回も呼ばない。
    ///        描き方: 1. 場面の的の深度を NON_PIXEL_SHADER_RESOURCE へ、生の AO を UNORDERED_ACCESS へ遷移させ（ResourceStateTracker）、2. AO の定数
    ///        （AmbientOcclusionCB）をリングに書いて、計算のルートシグネチャ（ルート CBV 1 本 + Bindless の旗。SetComputeRootSignature）と状態オブジェクト
    ///        （SetPipelineState1）を置き、DispatchRays（幅 × 高さ。レイ生成が画素ごとに深度から位置と法線を作り、短い光線を数本飛ばし、ミスのシェーダーが
    ///        「届いた」を返す）、3. 生の AO を読む状態へ、ぼかした AO を UNORDERED_ACCESS へ遷移させて、ぼかしの計算シェーダー（4 × 4 の箱。深さの近い画素だけ。
    ///        強さを掛ける）を Dispatch、4. ぼかした AO を PIXEL_SHADER_RESOURCE へ遷移させ、場面の的を描く先に置き直して（深度は DEPTH_WRITE に戻る）、番号 5 に
    ///        ぼかした AO を置き、掛け算のブレンド（BlendStateType::Multiply）の全画面の三角形で場面の色に掛ける（「AO だけを見る」のときは Opaque で、そのまま出す）。
    ///        終わりの描く先は場面の的のまま（PostEffectPass が見る）。番号 5 と計算のルートシグネチャは、後のパスが自分で置く（FW12-GPU-002）。
    ///        多重サンプル（MSAA。9aa）の場面では、深度を直に読めない（レイ生成は 1 サンプルの Texture2D で読む）ので、1. の前に SceneTargetPass::ResolveDepth が深度の
    ///        サンプル 0 を 1 サンプルの深度の的へ写し、それを読む（物の縁の画素は、サンプル 0 の物の深度で AO を求める）。掛ける先は多重サンプルの場面の的。
    ///        専用のパイプライン: 状態オブジェクト（ID3D12StateObject）は、DXIL のライブラリ（AmbientOcclusionLib.cso。export はレイ生成とミス）、シェーダーの無い
    ///        空のヒットグループ（光線は FORCE_OPAQUE と SKIP_CLOSEST_HIT_SHADER で、当たってもどのシェーダーも呼ばない）、シェーダーの設定（ペイロード 4 バイト、
    ///        属性 8 バイト）、パイプラインの設定（再帰 1）、大域のルートシグネチャ（計算のルートシグネチャと同じ 1 本。局所のルートシグネチャは無い）の
    ///        サブオブジェクトで作る。シェーダーテーブルは、アップロードのヒープのバッファ 1 本（192 バイト。レイ生成 0、ミス 64、ヒットグループ 128。記録は
    ///        識別子（GetShaderIdentifier）の 32 バイトだけで、表の頭は 64 の倍数、記録の幅は 32 の倍数）に、Initialize で 1 回書く（識別子は、状態オブジェクトが
    ///        生きている間は変わらない）。深度、TLAS、AO の的は、枡の番号を定数で渡して ResourceDescriptorHeap で引く（Bindless。記述子テーブルは置かない）。
    ///        AO の的（生とぼかした物。R8_UNORM、出力と同じ大きさ。UAV と SRV の枡）はこのパスが持ち、OnResize で作り直す（古い物と枡は遅延解放。FW12-GPU-003）。
    ///        AO の的は、視点の番号ごとに 1 組（8c-2。メインの視点の組は Initialize で、編集用の視点（Debug の Scene の窓）の組は最初の OnResize(RenderViewId::Editor, …) で
    ///        作る。Release では編集用の組を作らない）。Draw は、RenderContext の今の視点（m_viewFrame.m_id）の組と、その視点の場面の的を使う。専用のパイプラインと
    ///        シェーダーテーブルは、視点によらず 1 つ。
    ///        対応していない GPU では、Initialize で何も作らず（Info を 1 行）、Draw は何もしない（RenderSystem が、AO を頼まれたら Warn を 1 回出して off にする）。
    ///        F5 の読み直しには入れない（ライブラリと計算シェーダーを直したら、ビルドして起動し直す。掛ける PS は標準のシェーダーの表にあるので読み直せる）。
    class AmbientOcclusionPass final : public IRenderPass {
    public:
        /// @param sceneTargetPass 場面の的を持つパス（借用。同じ RenderSystem に、このパスより前に足す。RenderSystem はパスを逆の順に終える）
        explicit AmbientOcclusionPass(SceneTargetPass& sceneTargetPass);
        ~AmbientOcclusionPass() override;
        AmbientOcclusionPass(const AmbientOcclusionPass&) = delete;
        AmbientOcclusionPass& operator=(const AmbientOcclusionPass&) = delete;

        /// @brief 対応している GPU なら、計算のルートシグネチャ、状態オブジェクト、シェーダーテーブル、ぼかしの PSO、掛ける PSO（Multiply と Opaque）、AO の的を作る。
        ///        対応していない GPU では何も作らずに true。
        /// @return 成功したら true（作れなければ Error を出し、作った物を片付けて false）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;

        /// @brief view の視点の AO の的を新しい大きさで作り直す（まだ無ければ作る）。失敗したら Warn を 1 回だけ出し、作り直せるまで、その視点には描かない。
        void OnResize(RenderViewId view, int width, int height) override;
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"AmbientOcclusionPass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では描かない（PT0）

        /// @brief 専用のパイプライン（状態オブジェクトとシェーダーテーブル）を作れたか（RayQuery を使える GPU で、Initialize で作れたとき）。
        [[nodiscard]] bool IsPipelineCreated() const { return m_stateObject != nullptr; }

    private:
        /// @brief AO の的 1 枚（R8_UNORM。状態を追う資源と、SRV と UAV の枡）。
        struct OcclusionTexture {
            TrackedResource m_tracked;
            GpuDescriptor m_srv;
            GpuDescriptor m_uav;
        };

        /// @brief 視点 1 つ分の AO の的（8c-2）。
        struct ViewTextures {
            OcclusionTexture m_rawOcclusion;     ///< 生の AO（レイ生成が書く）
            OcclusionTexture m_blurredOcclusion; ///< ぼかした AO（ぼかしが書き、掛ける PS が読む）
            std::uint32_t m_width = 0;           ///< AO の的の大きさ（その視点の場面の的と同じでないフレームは描かない）
            std::uint32_t m_height = 0;
            bool m_hasWarnedResizeFailure = false; ///< 的の作り直しの失敗を Warn で知らせたか（作り直せたら消す）
        };

        /// @brief 計算のルートシグネチャ（ルート CBV 1 本 + CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED。DispatchRays の大域のルートシグネチャと、ぼかしの計算シェーダーで共用）を作る。
        [[nodiscard]] bool CreateRootSignature();

        /// @brief 状態オブジェクトを作る（shaderDirectory の AmbientOcclusionLib.cso）。
        [[nodiscard]] bool CreateStateObject(const std::filesystem::path& shaderDirectory);

        /// @brief シェーダーテーブル（アップロードのヒープ。識別子を 3 つ書く）を作る。
        [[nodiscard]] bool CreateShaderTable();

        /// @brief ぼかしの計算シェーダー（shaderDirectory の AmbientOcclusionBlurCS.cso）の PSO を作る。
        [[nodiscard]] bool CreateBlurPipelineState(const std::filesystem::path& shaderDirectory);

        /// @brief 掛ける全画面の三角形の PSO（Multiply と Opaque。場面の的の形式）を作っておく。
        [[nodiscard]] bool CreateApplyPipelineStates();

        /// @brief view の視点の AO の的 2 枚を width × height で作る（作ってあれば作り直す）。
        [[nodiscard]] bool CreateTextures(RenderViewId view, int width, int height);
        [[nodiscard]] bool CreateTexture(OcclusionTexture& texture, std::uint32_t width, std::uint32_t height, const wchar_t* name);

        /// @brief textures の 2 枚を遅延解放で手放し、大きさを 0 にする（無ければ何もしない）。
        void ReleaseTextures(ViewTextures& textures);

        /// @brief textures の 2 枚ができているか。
        [[nodiscard]] static bool HasTextures(const ViewTextures& textures);

        SceneTargetPass* m_sceneTargetPass = nullptr;                                           ///< 借用（場面の的（深度）と、切り替えるかの答え）
        GraphicsDevice* m_device = nullptr;                                                     ///< 借用（Application が所有し、パスより後に解放する）
        PipelineStateCache* m_pipelineStates = nullptr;                                         ///< 借用（RenderSystem が持ち、パスより後に手放す）
        std::shared_ptr<Shader> m_applyShader;                                                  ///< 標準の AmbientOcclusion（StandardShader::AmbientOcclusion。FullScreenVS + AmbientOcclusionApplyPS。RenderSystem と共有する）
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;                            ///< 計算のルートシグネチャ（大域のルートシグネチャ）
        Microsoft::WRL::ComPtr<ID3D12StateObject> m_stateObject;                                ///< 専用のパイプライン（対応していない GPU では空）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_shaderTable;                                   ///< シェーダーテーブル（アップロードのヒープ。192 バイト）
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_blurPipelineState;                        ///< ぼかしの計算シェーダーの PSO
        std::array<ViewTextures, static_cast<std::size_t>(RenderViewId::Count)> m_viewTextures; ///< 視点ごとの AO の的（番号は RenderViewId。編集用の視点の組は、最初の OnResize で作る）
        bool m_hasWarnedRingFull = false;                                                       ///< リングの区画の残りが足りずに AO を飛ばしたことを Warn で知らせたか（1 回だけ。視点によらない）
    };
} // namespace Engine
