#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <dxgiformat.h>

#include "Engine/Graphics/ResourceStateTracker.h"

struct ID3D12GraphicsCommandList;
struct ID3D12GraphicsCommandList4;
struct ID3D12GraphicsCommandList6;
struct ID3D12PipelineState;
struct ID3D12RootSignature;

namespace Engine {
    class GraphicsDevice;
    class RenderTarget;
    struct RenderFrame;
    struct RenderView;
    struct RenderViewFrame;

    /// @brief このフレームの物の表の場所（RenderSystem::Draw が並べ替えの後に書く。b1 のルート定数の最初の 2 つ。DOD-1 の ③）。
    struct ObjectTableLocation final {
        std::uint32_t m_srvIndex = 0; ///< 物の表のバッファ（アップロードのリング全体の生の SRV。GraphicsDevice::GetUploadRingSrvIndex）の枡の番号
        std::uint32_t m_offset = 0;   ///< 物の表の頭（リングのバッファの頭からのバイトの位置）
    };

    /// @brief パスに渡す借用の束と、今の描く先。1 つの記録の束（コマンドリスト 1 本）の記録の間だけ有効（RenderSystem が束ごとに作る。7d の ③）。
    /// @note  描く先の切り替えは BindTarget と BindBackBuffer に集める（パスは GraphicsDevice::BindBackBuffer を直に呼ばない。今の描く先が分からなくなり、
    ///        PSO の鍵の形式（GetTargetColorFormat / GetTargetDepthFormat）が描く先と食い違うため）。
    ///        遷移の列（m_stateTracker）は束ごとに 1 つ（並べて記録する束が、同じ列に同時にためないため）。資源の状態は持ち主の TrackedResource が持つので、
    ///        並べて記録する束の間で同じ資源を Transition で書かない（影の束は影の絵だけ、場面の束は場面の的だけ。裏のバッファと最後の的の遷移は主の前と後の束だけ。FW12-GPU-010）。
    ///        束の頭の結び付け（ルートシグネチャ、b0・b8、テクスチャの番号、描く先、出力の大きさと的）は RenderSystem が置く（パスは束の中の前のパスにだけ頼る）。
    ///        パスが画面の大きさを読むときは m_outputWidth / m_outputHeight を読む（GraphicsDevice::GetWidth / GetHeight（裏のバッファの大きさ）を読まない。8c-1）。
    ///        出力（パスが描く最後の先）は、Release では裏のバッファと深度バッファ、Debug では最後の的（m_outputTarget。Game の窓に出す。8c-1）。パスは BindBackBuffer で
    ///        出力に戻るので、どちらかを知らずに描く。本物の裏のバッファは BindSwapChainBuffer で置く（ImGuiPass だけ）。
    ///        編集用の視点（Debug の Scene の窓。8c-2）を記録する間は、出力の大きさと的（m_outputWidth / m_outputHeight / m_outputTarget）が編集用の物になる
    ///        （パスは BindBackBuffer で編集用の的に戻る。視点ごとに RenderContext を作るので、パスは視点を知らずに描く）。
    ///        視点で変わる値（view、projection、カメラの位置、ポストエフェクトと空の設定、影の段、AO を描くか）は、今の視点（m_viewFrame と GetView）から読む
    ///        （RenderFrame のメインのビューを直に読まない。8c-2）。m_frame から読むのは、視点に依らない値（描画の要求、光、レイの影の印）だけ。
    struct RenderContext {
        GraphicsDevice& m_device;
        ID3D12GraphicsCommandList* m_commandList;            ///< この束のコマンドリスト（借用。束の記録の間だけ有効）
        ID3D12GraphicsCommandList4* m_raytracingCommandList; ///< 同じリストの、加速構造と DispatchRays の口（RayQuery を使えない GPU では nullptr。7c）
        ID3D12GraphicsCommandList6* m_meshShaderCommandList; ///< 同じリストの、メッシュシェーダーを流す口（メッシュシェーダーを使えない GPU では nullptr。7b）
        const RenderFrame& m_frame;
        const RenderViewFrame& m_viewFrame;                                ///< 今の視点の、このフレームの値（借用。RenderSystem::Draw が視点ごとに作る。視点の番号、影の段、AO を描くか。8c-2）
        ResourceStateTracker& m_stateTracker;                              ///< この束の遷移の列（借用。RenderSystem が束ごとに持つ。パスはためて、束の中で出し切る）
        RenderTarget* m_target = nullptr;                                  ///< 今の描く先（借用。nullptr は出力（BindBackBuffer）か本物の裏のバッファ（BindSwapChainBuffer）。BindTarget と、その 2 つだけが書き換える）
        std::optional<std::uint32_t> m_shadowMapSrvIndex;                  ///< このフレームの影の絵の SRV の枡の番号（ShadowPass があれば RenderSystem が束の頭で置く。無ければ置いていない）
        std::optional<std::uint32_t> m_sceneAccelerationStructureSrvIndex; ///< このフレームの場面の TLAS の SRV の枡の番号（レイの影か遮蔽（AO）のフレームだけ。番号 7。AmbientOcclusionPass は、この番号を自分の定数で受ける。7c）
        std::optional<std::uint32_t> m_raytracingGeometryTableSrvIndex;    ///< このフレームの幾何の表の SRV の枡の番号（同じ。番号 8）
        std::optional<ObjectTableLocation> m_objectTable;                  ///< このフレームの物の表の場所（RenderSystem が束の頭で置く。書けなかったフレーム（リングが溢れた）は無く、描く要求を描かない。DOD-1 の ③）
        int m_outputWidth = 0;                                             ///< 出力の幅（パスが描く最後の先の大きさ。RenderSystem::GetOutputWidth の値を、RenderSystem が束の頭で置く。8c-1）
        int m_outputHeight = 0;                                            ///< 出力の高さ（同じ）
        RenderTarget* m_outputTarget = nullptr;                            ///< 出力の的（借用。Debug の最後の的。編集用の視点（8c-2）では編集用の的。nullptr なら出力は裏のバッファと深度バッファ。RenderSystem が束の頭で置く。8c-1）
        std::span<RenderTarget* const> m_displayTargets;                   ///< ImGui の窓に出す的の列（借用。Debug の最後の的と編集用の的のうち、作ってある物。Release は空）。最後に描くパス（ImGuiPass）が、読む状態へ遷移させる。RenderSystem が束の頭で置く（8c-2）
        std::uint64_t m_reservedRingBytes = 0;                             ///< リングの区画の終わりに残す大きさ（バイト。後に、区画の残りを数えずに定数を切り出す物の分）。入る分だけ切り出すパスは、GetUsableRingBytes で残りからこれを除いて数える。Debug で編集用の視点を描くフレームの、メインの視点の後の束だけ、RenderSystem が編集用の視点の分を入れる（8c-2。FW12-GPU-004）。ほかは 0
        bool m_isSwapChainBufferBound = false;                             ///< BindSwapChainBuffer で本物の裏のバッファを置いたか（ImGuiPass の後。RenderSystem::RestoreFrameBindings はアサートで止める）
        ID3D12RootSignature* m_computeRootSignature = nullptr;             ///< 標準の計算のルートシグネチャ（借用。RenderSystem が束の頭で置く。9e4。BindComputePipeline が置く）
        std::uint64_t m_frameConstantsGpuAddress = 0;                      ///< この束の視点の FrameCB の GPU の番地（計算のルートシグネチャの b0 に置く。RenderSystem が束の頭で置く。9e4）
        RenderTarget* m_sceneColorOverride = nullptr;                      ///< PostEffectPass が場面の色の代わりに読む 1 サンプルの的（借用。パストレースの視点で PathTracePass が入れる。nullptr なら場面の的を読む。PT0）

        /// @brief 標準の計算のルートシグネチャと、この束の視点の FrameCB（b0）と、計算の PSO（PipelineStateCache::FindOrCreateCompute の物）を置く（9e4）。
        ///        計算のルートシグネチャは描画の物と別の欄なので、置いても描画のルートシグネチャと結び付けは崩れない（PSO は次の描画のパスが置く。FW12-GPU-002）。
        ///        置いた後に SetComputeConstants と SetComputeIndices で引数を置き、DispatchCompute で流す。b11 と b12 は、流すたびに置く（置かない引数は、
        ///        同じルートシグネチャの前の計算の値のまま。リストの頭と、別のルートシグネチャ（AO、スキンの位置）の後は、置いていない番地のまま）。
        /// @param pipelineState 計算の PSO（nullptr なら何もせず false）
        /// @return 置けたら true（ルートシグネチャが無いか、PSO が nullptr なら false）
        [[nodiscard]] bool BindComputePipeline(ID3D12PipelineState* pipelineState);

        /// @brief b11 の計算の定数を、リングから切り出して置く（BindComputePipeline の後。中身は CS が ENGINE_COMPUTE_CONSTANTS_REGISTER（b11）に書いた cbuffer の並び。16 の倍数でなくてもよい）。
        ///        後ろは 256 の境界まで 0 で埋める（空なら 0 を 256 バイト置く）。ルート CBV は大きさを持たず、CS は自分の cbuffer の大きさまで読むので、
        ///        CS の cbuffer より短い定数を渡さないこと（256 バイトより後ろは、リングのほかの中身を読む）。b11 を読む CS は、流す前に必ずこれを呼ぶ。
        /// @return kMaxComputeConstantsBytes を超えたら Error を出して false。リングが溢れたら false（Error は UploadRing が出す）
        [[nodiscard]] bool SetComputeConstants(std::span<const std::byte> constants);

        /// @brief b12 の資源の番号を置く（BindComputePipeline の後。firstIndex から順に。CS は GetComputeIndex(番号) で読む）。
        /// @note  firstIndex + 数が kComputeIndexCount を超える分はアサート（Release では置かない）。
        void SetComputeIndices(std::span<const std::uint32_t> indices, std::uint32_t firstIndex = 0);

        /// @brief ためたバリアを出してから、計算を流す（Dispatch。群の数は x × y × z。どれかが 0 なら何もしない。どれかが 1 つの次元の上限
        ///        D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION（65535）を超えたらアサート（Release では流さない））。
        void DispatchCompute(std::uint32_t groupCountX, std::uint32_t groupCountY = 1, std::uint32_t groupCountZ = 1);

        /// @brief target を描く状態へ遷移させ（色は RENDER_TARGET、深度は DEPTH_WRITE）、ためたバリアを全部出してから、描く先に置く（Viewport とシザーも的の大きさに）。消さない。
        /// @note  ためたバリア（読む側の遷移。前の段の的を PIXEL_SHADER_RESOURCE へ、など）も、ここで同じ 1 回の ResourceBarrier に入る。
        void BindTarget(RenderTarget& target);

        /// @brief target の色だけを描く先に置く（色を RENDER_TARGET へ遷移させ、ためたバリアを出してから、DSV を置かずに RTV を 1 枚置く。Viewport とシザーも的の大きさに）。
        ///        深度は遷移させない（同じ的の深度をシェーダーが読む全画面の段（AtmospherePass。9e2w の a⑤）が、深度を PIXEL_SHADER_RESOURCE にしたまま色に描くため）。消さない。
        /// @note  PSO の鍵の深度の形式は DXGI_FORMAT_UNKNOWN、深度は DepthStencilStateType::Disabled にする。m_target は target になる（GetTargetDepthFormat は target の深度の形式を
        ///        返すので、鍵は呼ぶ側が書く）。描き終えたら BindTarget(target) で深度ごと置き直す。
        void BindTargetColorOnly(RenderTarget& target);

        /// @brief 出力（最後の的があればそれ、無ければ裏のバッファと深度バッファ）を描く先に戻す（ためたバリアを出してから。Viewport とシザーも出力の大きさに）。消さない。
        /// @note  最後の的は、前の束の終わり（影の束と場面の束を記録する前）で RenderSystem が描く状態にしてあるので、遷移を積まない（並べて記録する影の束と場面の束が、同じ資源の状態を書かないため。
        ///        FW12-GPU-010。描く状態でなければアサートで止まる）。裏のバッファは BeginFrame が RENDER_TARGET にしてあるので、遷移は読むだけ。
        void BindBackBuffer();

        /// @brief 入る分だけ切り出すパス（粒、スプライト、デバッグの線）と、残りを数えてから定数を切り出すパス（AO）が使ってよい、リングの区画の残り（バイト）。
        ///        UploadRing::GetRemainingBytes(alignment) から m_reservedRingBytes を除いた分（足りなければ 0）。
        /// @param alignment 切り出すときに TryAllocate に渡す境界（2 のべき乗で UploadRing::kMaxAlignment 以下）
        [[nodiscard]] std::uint64_t GetUsableRingBytes(std::uint32_t alignment) const;

        /// @brief 描く物の番号（RenderItem::m_objectIndex）を、物の表の場所と一緒に b1 のルート定数に置く（描く要求ごとに、Draw の前に呼ぶ。DOD-1 の ③）。
        /// @param objectIndex 描く要求の物の表の番号
        /// @return 物の表が無いフレーム（m_objectTable が空）は何もせず false（呼ぶ側は、その要求を描かない）
        [[nodiscard]] bool BindObject(std::uint32_t objectIndex) const;

        /// @brief 本物の裏のバッファと深度バッファを描く先に置く（ためたバリアを出してから。Viewport とシザーも窓の大きさに）。消さない。
        /// @note  使うのは ImGuiPass だけ（最後の的を Game の窓に出し、ImGui の窓を裏のバッファに描く。8c-1）。後の束の最後のパスなので、この後に描くパスは無い。
        void BindSwapChainBuffer();

        /// @brief 今の描く先の色と深度の形式（PSO の鍵の m_renderTargetFormat と m_depthFormat に入れる。持たない物は DXGI_FORMAT_UNKNOWN）。
        [[nodiscard]] DXGI_FORMAT GetTargetColorFormat() const;
        [[nodiscard]] DXGI_FORMAT GetTargetDepthFormat() const;

        /// @brief 今の描く先の 1 画素のサンプルの数（PSO の鍵の m_sampleCount に入れる。多重サンプル（MSAA）の場面の的なら 2 以上、出力と本物の裏のバッファは 1。9aa）。
        [[nodiscard]] std::uint32_t GetTargetSampleCount() const;

        /// @brief 今の視点の描画のパラメーター（m_viewFrame.m_view。view、projection、カメラの位置、消す色、ポストエフェクトと空の設定。8c-2）。
        [[nodiscard]] const RenderView& GetView() const;
    };
} // namespace Engine
