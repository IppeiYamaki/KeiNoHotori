#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#if ENGINE_DEBUG_TOOLS
#include <d3d12sdklayers.h>
#endif

#include "Engine/Graphics/DeferredReleaseQueue.h"
#include "Engine/Graphics/DescriptorAllocator.h"
#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/GpuFence.h"
#include "Engine/Graphics/GpuMemoryCounters.h"
#include "Engine/Graphics/GpuUploadHeapState.h"
#include "Engine/Graphics/GpuTimestampQueries.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Graphics/ResourceUploader.h"
#include "Engine/Graphics/Resources/ImageData.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    /// @brief GraphicsDevice を作るときの設定。
    struct GraphicsDeviceDesc {
        HWND m_window = nullptr;      ///< 描く先のウィンドウ
        int m_width = 0;              ///< クライアント領域の幅（1 以上）
        int m_height = 0;             ///< クライアント領域の高さ（1 以上）
        bool m_isVSyncEnabled = true; ///< Present を垂直同期に合わせるか
        bool m_isFrameLatencyWaitable = false; ///< 待てるスワップチェーン（DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT）で作るか（settings.json の graphics.frameLatencyWaitable。Backlog 14）
        std::uint32_t m_maxFrameLatency = 1;   ///< 待てるスワップチェーンの最大の先行フレーム数（1〜3。settings.json の graphics.maxFrameLatency。待てないときは使わない）
        bool m_isGpuUploadHeapEnabled = false; ///< 物の表を GPU Upload Heap のリングに置くか（settings.json の graphics.gpuUploadHeap。対応していなければ使わない。Backlog 15）
#if ENGINE_DEBUG_TOOLS
        bool m_isGpuBasedValidationEnabled = false; ///< GPU ベースの検証を有効にするか（デバッグレイヤーが取れたときだけ効く。重いので既定は切る）
        bool m_isDebugLayerEnabled = true;          ///< D3D12 のデバッグレイヤーを入れるか（false なら GPU ベースの検証も入らない。DRED はいつも入れる。エンジン化の E0 ③）
#endif
    };

    /// @brief D3D12 の最下層。デバイス、キュー、スワップチェーン、裏のバッファと深度バッファ、コマンドリスト、フレームの重ね合わせ（フェンス）を管理する。
    /// @note  何を描くかを知らない。Mesh や Material を知らない。
    ///        D3D11 の GraphicsDevice との違い（D3D11 では即時のコンテキストに命令を出し、ドライバーが順番と同期を見ていた）:
    ///        - 命令は、記録の束（kCommandListSlotCount 本のコマンドリスト。番号 0 は BeginFrame が開く主の束、ほかは RenderSystem が OpenCommandList で開く。
    ///          別のスレッドで同時に記録できる。7d の ③）に記録し、EndFrame で束の順にまとめてキューに出す（ExecuteCommandLists）。
    ///        - 束ごと × フレームごとのコマンドアロケーターと裏のバッファは kFrameCount 組あり、同じ番号の組を次に使うときは、その組を使ったフレームの
    ///          GPU の仕事が終わるまでフェンスで待つ（BeginFrame）。番号はスワップチェーンの裏のバッファの番号と同じ。
    ///        - 裏のバッファの状態（PRESENT と RENDER_TARGET）は、自分でバリアで遷移させる（ResourceStateTracker。描く先の的と同じ Tracker でためて出す）。
    ///        - シェーダーから見えるディスクリプタヒープ（CBV_SRV_UAV）は 1 本だけ持ち（GpuDescriptorHeap。テクスチャの SRV などの固定の枡を貸す）、BeginFrame でコマンドリストに置く。
    ///        - 窓の大きさを変えるときは、GPU の仕事を全部待ってから裏のバッファを作り直す（Resize）。
    ///        - Debug では、デバッグレイヤーを有効にし、デバッグレイヤーの文を Logger に流す（GPU ベースの検証は、GraphicsDeviceDesc の
    ///          m_isGpuBasedValidationEnabled が true のときだけ入れる。既定は切る）。デバイスが落ちたときは DRED の記録
    ///          （最後に終わった命令の前後と、ページフォールトの資源）を Error に出し、Finalize で生き残っているオブジェクトをデバッガーの出力の窓に報告する。
    ///        - 描画の時間（7d）: GPU のタイムスタンプのクエリを組ごとの区画に記録し（BeginGpuTiming / EndGpuTiming。GpuTimestampQueries）、EndFrame で読み戻しの
    ///          バッファへ写して、同じ番号の組を次に使う BeginFrame がフェンスを待った後に読む（GetCompletedGpuTimings。読み戻しと同じ 3 段）。
    ///        - 計算のキュー（7d の ②）: 直接のキューのほかに計算のキュー（COMPUTE）を 1 本持ち、組ごとのアロケーターとリスト 1 本と 2 本目のフェンスで、スキンの計算と
    ///          加速構造の作成（RaytracingScene::Build）を先に出す（OpenComputeCommandList / SubmitCompute）。直接のキューは EndFrame で、その仕事を GPU 側で
    ///          待ってから出す（ID3D12CommandQueue::Wait。CPU は待たない）。CPU が待つのは BeginFrame の直接のフェンスだけ（直接 N が計算 N を待つので、
    ///          遅延解放・枡・リングの区画・計算のアロケーターの再利用は、直接のフェンスの値で足りる）。
    ///        - 写しのキュー（7d の ④）: 読み込みの写し（ResourceUploader）は写しのキュー（COPY）に出し、直接のキューが GPU 側で待ってから後処理（テクスチャを COMMON から
    ///          読む状態へ）を出す。キューをまたぐ資源は COMMON を経由する（FW12-GPU-009）。
    class GraphicsDevice final {
    public:
        /// @brief 裏のバッファの枚数 = フレームの資源（コマンドアロケーター、フェンスの値）の組の数。番号は IDXGISwapChain3::GetCurrentBackBufferIndex で取る。
        static constexpr std::uint32_t kFrameCount = 3;
        /// @brief 記録の束のコマンドリストの数（番号 0 は BeginFrame が開く主の束（消去）。ほかは RenderSystem が OpenCommandList で開く。どの束を何に使うかは
        ///        RenderSystem が決める（0 前、1 影、2 場面、3 後）。7d の ③）。
        static constexpr std::uint32_t kCommandListSlotCount = 4;

        /// @brief 記録の束のコマンドリストの借用の束（同じリストの 3 つの口。開いている間だけ有効）。
        struct CommandListHandle {
            ID3D12GraphicsCommandList* m_list = nullptr;
            ID3D12GraphicsCommandList4* m_list4 = nullptr; ///< 加速構造と DispatchRays の口（RayQuery を使えない GPU では nullptr。7c）
            ID3D12GraphicsCommandList6* m_list6 = nullptr; ///< DispatchMesh の口（メッシュシェーダーを使えない GPU では nullptr。7b）
        };
        /// @brief 裏のバッファの色の形式（PSO の RTVFormats に入れる。PipelineStateKey::m_renderTargetFormat）。
        static constexpr DXGI_FORMAT kBackBufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        /// @brief 深度バッファの形式（PSO の DSVFormat に入れる。PipelineStateKey::m_depthFormat）。
        static constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

        GraphicsDevice() = default;
        ~GraphicsDevice();
        GraphicsDevice(const GraphicsDevice&) = delete;
        GraphicsDevice& operator=(const GraphicsDevice&) = delete;

        /// @brief デバイス、キュー、スワップチェーン、裏のバッファと深度バッファ、コマンドリスト、フェンスを作る。
        /// @note  Alt+Enter の排他の全画面は DXGI に扱わせない（DXGI_MWA_NO_ALT_ENTER。画面を持たない高性能のアダプターでは DXGI ERROR #80 で失敗するため）。
        ///        全画面が要るときは、Window 側で枠なしの最大化として作る。
        /// @return 成功したら true。初期化済みなら何もせず true
        [[nodiscard]] bool Initialize(const GraphicsDeviceDesc& desc);

        /// @brief GPU の仕事を全部待ってから、すべての資源を解放する。何度呼んでもよい。
        /// @note  デバイスが落ちた後（IsDeviceLost）は、資源を Release せずに捨てる（落ちたデバイスに出した命令が参照する資源を Release すると、
        ///        ランタイムの中で落ちることがある。Application はこの後にプロセスを終えるので、漏れてよい）。
        void Finalize();

        /// @brief バックバッファの大きさを変える（GPU の仕事を全部待ち、裏のバッファと深度バッファを作り直す）。
        /// @return 成功したら true（0 以下の大きさ、フレームの途中、デバイスが落ちた後は false）
        /// @note  失敗したら、裏のバッファと深度バッファは無い状態になり、次の Resize が成功するまで BeginFrame は何もしない（Error は Resize が出す）。
        [[nodiscard]] bool Resize(int width, int height);

        /// @brief フレームを始める（EndFrame と対）。この番号の組を使ったフレームの GPU の仕事を待ち、主の束（番号 0）のアロケーターとコマンドリストを Reset し、
        ///        裏のバッファを RENDER_TARGET に遷移させて、裏のバッファと深度バッファを描く先に置いて消す。
        /// @note  失敗したとき（デバイスが落ちた後など）はフレームを開かない（IsFrameOpen が false。EndFrame は何もしない）。
        void BeginFrame(const std::array<float, 4>& clearColor);

        /// @brief 記録の束のコマンドリストを開く（CloseCommandList か EndFrame と対。BeginFrame と EndFrame の間で、束ごとに 1 フレームに 1 回）。この組のその束の
        ///        アロケーターで Reset し、シェーダーから見えるヒープを置く（ヒープはリストごとに置く）。
        /// @param slot             束の番号（1 以上 kCommandListSlotCount 未満。0 は BeginFrame が開く）
        /// @param isMainThreadList 主のスレッドの今のリストにするか（GetCommandList が返す物。ワーカーが開く束は false）
        /// @return 開いたリストの口。フレームの外、番号の外、同じフレームの 2 回目、Reset に失敗したときは nullopt（Error）
        /// @note  別のスレッドから同時に呼べる（束が違えば触る物が違う。7d の ③）。ためた遷移の列は RenderSystem が束ごとに持つ（RenderContext::m_stateTracker）。
        [[nodiscard]] std::optional<CommandListHandle> OpenCommandList(std::uint32_t slot, bool isMainThreadList);

        /// @brief 記録の束のコマンドリストを閉じる（OpenCommandList と対。EndFrame が束の順に出す。最後に出す束は閉じずに EndFrame に渡してよい）。
        /// @note  Close が失敗したら（記録に誤りがある）、Error を出して HasFrameRecordingFailed を true にする（EndFrame は出さずに描くのを止める）。別のスレッドから同時に呼べる。
        void CloseCommandList(std::uint32_t slot);

        /// @brief 開いている束のコマンドリストの口（借用。保持し続けない。開いていない束はアサート）。
        [[nodiscard]] CommandListHandle GetCommandListHandle(std::uint32_t slot) const;

        /// @brief 束のコマンドリストが開いているか（OpenCommandList から CloseCommandList の間）。
        [[nodiscard]] bool IsCommandListOpen(std::uint32_t slot) const;

        /// @brief 裏のバッファを RENDER_TARGET へ遷移させ（ふつうはもう RENDER_TARGET）、tracker にためたバリアを全部 commandList に出してから、裏のバッファと深度バッファを
        ///        描く先に置き、Viewport と Scissor を窓の大きさにする。消さない。
        /// @param tracker     ためた遷移の列（束ごと。裏のバッファの遷移もここにためて出す）
        /// @param commandList 置くコマンドリスト（開いている束の物）
        /// @note  パスは直に呼ばず、RenderContext::BindBackBuffer を使う（今の描く先を覚えるため）。D3D12 ではシザーのテストがいつも有効で、置かなければ空の矩形なので
        ///        何も描かれない。Viewport と一緒に置く。フレームの外では何もしない。
        void BindBackBuffer(ResourceStateTracker& tracker, ID3D12GraphicsCommandList* commandList);

        /// @brief フレームを終える（BeginFrame と対）。最後の束のリストに、裏のバッファの PRESENT への遷移と GPU の時間の終わりを積んで閉じ、束を slotOrder の順に
        ///        まとめてキューに出し（このフレームに開いた束だけ。計算のキューに出した仕事があれば、GPU 側で待たせてから）、画面に表示し、フェンスにこのフレームの値を積む。
        /// @param slotOrder 出す束の順（最後の束は開いたまま渡す。ほかは閉じてある。開いていない束は飛ばす）
        /// @note  Present がデバイスの落ちたこと（DXGI_ERROR_DEVICE_REMOVED か DXGI_ERROR_DEVICE_RESET）を返したら、Error を出して IsDeviceLost を true にする
        ///        （それ以降は描かない）。Resize と BeginFrame の失敗と、Finalize の前の確かめ（GetDeviceRemovedReason）でも同じ。
        ///        どれかの束の Close が失敗していたら（記録に誤りがある。Debug ではデバッグレイヤーが直前に文を出している）、出さずに HasFrameRecordingFailed を true にする。
        ///        閉じられなかったリストは次の Reset も失敗し続ける（E_INVALIDARG）ので、それ以降の BeginFrame は何もしない（Application が周回を抜ける）。
        void EndFrame(std::span<const std::uint32_t> slotOrder);

        /// @brief キューに積んだ GPU の仕事を全部待つ（Resize と Finalize が使う。資源を作り直す前など、同期が要る所でも使える）。
        /// @note  待っている間にデバイスが落ちることがある（落ちたデバイスのフェンスは UINT64_MAX で終わる）。待った後にその印なら GetDeviceRemovedReason で確かめ、
        ///        落ちていれば Error を出して IsDeviceLost を true にする。待った後に資源を手放す側は、IsDeviceLost を見てから手放し方を選ぶ（Release か捨てるか）。
        void WaitForGpu();

        /// @brief 描いた絵の資源（source。裏のバッファか RenderTarget の色）を読み戻しのヒープのバッファへ写す命令を、主の今のコマンドリスト（GetCommandList）に記録する
        ///        （読み戻しの 1 段目。TryReadBackBuffer と対。8c-1 で、裏のバッファに決め打ちの形から広げた）。
        /// @param source 写す元（R8G8B8A8_UNORM の 2D テクスチャ。状態は持ち主の物を使い、写す間だけ COPY_SOURCE にして元の状態へ戻す）
        /// @return 記録できたら true。フレームの外、同じフレームの 2 回目、元の資源が無い、形式が R8G8B8A8_UNORM の 2D テクスチャでない、大きさが 0、API の失敗は false
        ///         （Error か Warn を出す）
        /// @note  BeginFrame と EndFrame の間で、全部の束を記録した後に主のスレッドで呼ぶ（遷移は GraphicsDevice の遷移の列で積む。ほかの束が同じ資源の状態を
        ///        書いている間に呼ばない。FW12-GPU-010）。TryReadBackBuffer は 1 画素 4 バイトのまま写すので、形式は R8G8B8A8_UNORM だけ。
        ///        読み戻しのバッファ（D3D12_HEAP_TYPE_READBACK。行の間隔は GetCopyableFootprints が返す 256 の倍数）は呼ぶたびに作り、TryReadBackBuffer が読んだ後に手放す。
        ///        Release にも置く（FW12-DBG-001）。
        [[nodiscard]] bool RequestReadback(TrackedResource& source);

        /// @brief 今の裏のバッファを読み戻す（RequestReadback の短縮）。裏のバッファは RENDER_TARGET → COPY_SOURCE → RENDER_TARGET と遷移する（EndFrame が PRESENT に戻す
        ///        前提を保つ）。FLIP_DISCARD なので、Present の後の裏のバッファは中身が決まっていない（全部のパスを描いた後、EndFrame の前に呼ぶ）。
        [[nodiscard]] bool RequestBackBufferReadback();

        /// @brief RequestReadback で写した絵を、GPU が写し終えるのを待ってから読み、上の行から隙間の無い RGBA8 にする（読み戻しの 2 段目と 3 段目）。
        /// @return 読んだ絵。頼みが無い、フレームの中、EndFrame が命令を出せなかった、デバイスが落ちた、Map の失敗は std::nullopt（Error か Warn を出す）
        /// @note  EndFrame の後（フレームの外）で呼ぶ。写す命令を含むフレームの EndFrame で積んだフェンスの値を待つので、呼んだスレッドは GPU がそのフレームを
        ///        終えるまで止まる。D3D11 の「staging に CopyResource して Map」の 1 段（待ちはドライバーの中）が、D3D12 では「写す命令を記録 → 出す →
        ///        フェンスを待つ → Map」の 3 段になり、同じフレームの中では読めない（readback の guide）。
        [[nodiscard]] std::optional<ImageData> TryReadBackBuffer();

        /// @brief GPU のマーカーの区切りを始める（EndMarker と対）。
        /// @param commandList 区切りを積むコマンドリスト（開いている束の物。借用）
        /// @param name        区切りの名前（0 終端。借用。呼んでいる間だけ使う）
        /// @note  PIX の旧来の形の印（GpuMarkerBlob.h。BeginEvent の Metadata 2。8i で WinPixEventRuntime から自作に替えた）をコマンドリストに付ける。
        ///        PIX と RenderDoc で描画の区切りに名前が付き、DRED の記録にも
        ///        文脈として出る。フレームの外（BeginFrame と EndFrame の間でない所）では何もしない。Release にも置く（FW12-DBG-001）。ふつうは GpuMarkerScope で囲む。
        ///        別のスレッドから同時に呼べる（リストが違えば触る物が違う）。
        void BeginMarker(ID3D12GraphicsCommandList* commandList, const wchar_t* name);

        /// @brief GPU のマーカーの区切りを終える（BeginMarker と対）。
        void EndMarker(ID3D12GraphicsCommandList* commandList);

        /// @brief GPU の時間の区切りの名前のうち、GraphicsDevice が記録する物（RenderSystem が、CPU の同じ区切りに同じ名前を使う。7d）。
        static constexpr const wchar_t* kFrameTimingName = L"Frame";           ///< フレーム全体（CPU は Draw の始めから EndFrame の終わりまで、GPU はコマンドリストの頭から終わりまで）
        static constexpr const wchar_t* kBeginFrameTimingName = L"BeginFrame"; ///< フレームの始め（CPU はフェンスの待ちと Reset、GPU は裏のバッファと深度バッファの消去）
        static constexpr const wchar_t* kEndFrameTimingName = L"EndFrame";     ///< フレームの終わり（CPU は Close、ExecuteCommandLists、Present、Signal。GPU は測らない）

        /// @brief GPU の時間の区切りを始める（EndGpuTiming と対。commandList にタイムスタンプのクエリを積む）。
        /// @param commandList 積むコマンドリスト（開いている束の物。借用。終わりも同じリストに積む）
        /// @param name        区切りの名前（0 終端のリテラル。借用。GpuTimingResult に入る）
        /// @return 区切りの番号（EndGpuTiming に渡す）。フレームの外、クエリを作れなかった GPU、区画がいっぱいのときは nullopt（記録しない）
        /// @note  結果は、同じ番号の組を次に使う BeginFrame（kFrameCount フレーム後）がフェンスを待った後に読み、GetCompletedGpuTimings で返す。
        ///        ふつうは GPU のマーカーと同じ区切りで取る（RenderSystem::Draw）。Release にも置く（FW12-DBG-001 の「囲まない物」）。別のスレッドから同時に呼べる。
        [[nodiscard]] std::optional<std::uint32_t> BeginGpuTiming(ID3D12GraphicsCommandList* commandList, const wchar_t* name);

        /// @brief GPU の時間の区切りを終える（BeginGpuTiming と対。nullopt なら何もしない）。
        void EndGpuTiming(ID3D12GraphicsCommandList* commandList, std::optional<std::uint32_t> section);

        /// @brief 同じ番号の組を最後に使ったフレーム（kFrameCount フレーム前）の GPU の時間の結果（ms。直接のリストの区切りの後に、計算のリストの区切り（kComputeTimingName）。
        ///        BeginFrame がフェンスを待った後に読む。次の BeginFrame まで有効。そのフレームを開けなかったときと、クエリを作れなかったときは空）。
        [[nodiscard]] std::span<const GpuTimingResult> GetCompletedGpuTimings() const { return m_completedGpuTimings; }

        /// @brief 計算のキューの GPU の時間の区切りの名前（OpenComputeCommandList から SubmitCompute まで。7d の ②）。
        static constexpr const wchar_t* kComputeTimingName = L"Compute";

        /// @brief 計算のキューに出すコマンドリストを開く（SubmitCompute と対。BeginFrame と EndFrame の間で、1 フレームに 1 回）。この組の計算のアロケーターで Reset し、
        ///        シェーダーから見えるヒープを置き、計算の区切り（マーカーと GPU の時間）を始める。
        /// @return 開いたリスト（ID3D12GraphicsCommandList4 の口。加速構造を作れる。借用。SubmitCompute まで有効）。フレームの外、同じフレームの 2 回目、Reset に失敗したとき、
        ///         RayQuery を使えない GPU（4 の口が無い）では nullptr（Error を出すのは、フレームの外と 2 回目と失敗のとき）
        /// @note  7d の ②: RaytracingScene::Build（スキンの計算シェーダー、BLAS の作成と更新、TLAS の作成）を、直接のリストの代わりにここに記録して SubmitCompute で先に出す。
        ///        GPU が計算を始めている間に、CPU はパスを記録する。直接のキューは EndFrame で、この仕事を GPU 側で待ってから出す（ID3D12CommandQueue::Wait。CPU は待たない）。
        ///        計算のリストで毎フレーム書く物（スキンの位置と BLAS）は、直接のキューが前のフレームの物を読んでいる間に書かないように、組ごとに持つ（SkinnedRaytracingResources）。
        [[nodiscard]] ID3D12GraphicsCommandList4* OpenComputeCommandList();

        /// @brief 計算のリストを閉じて計算のキューに出し、計算のフェンスに積む（OpenComputeCommandList と対）。
        /// @return 出せたら true。閉じられなかった（記録に誤りがある）ときは Error を出して false（直接のリストと同じく、それ以降は描くのを止める）
        [[nodiscard]] bool SubmitCompute();

        /// @brief 計算のキュー（借用。保持し続けない）。
        [[nodiscard]] ID3D12CommandQueue* GetComputeQueue() const { return m_computeQueue.Get(); }

        /// @brief OpenComputeCommandList と SubmitCompute の間か。
        [[nodiscard]] bool IsComputeCommandListOpen() const { return m_isComputeCommandListOpen; }

        /// @brief デバイス（借用。保持し続けない）。
        [[nodiscard]] ID3D12Device* GetDevice() const { return m_device.Get(); }

        /// @brief 直接のキュー（借用。保持し続けない）。
        [[nodiscard]] ID3D12CommandQueue* GetCommandQueue() const { return m_commandQueue.Get(); }

        /// @brief 主のスレッドの今のコマンドリスト（BeginFrame が開いた主の束か、RenderSystem が isMainThreadList で最後に開いた束。借用。保持し続けない。
        ///        BeginFrame と EndFrame の間で、その束が開いている間だけ呼ぶ。外で呼ぶのは誤り（アサート）。パスは RenderContext::m_commandList を使う）。
        /// @note  使うのは、Texture::WriteR8Region と WriteRgba8Region のフレームの中の写し（字のアトラスと、地形の表面の絵 = 前の束。9e2n）と、RequestReadback。
        [[nodiscard]] ID3D12GraphicsCommandList* GetCommandList() const;

        /// @brief RayQuery（インラインのレイトレーシング。DXR の段 1.1 以上）を使えるか（Initialize で問い合わせる。7c の影の方式 RayTraced が使う）。
        [[nodiscard]] bool IsRayQuerySupported() const { return m_raytracingDevice != nullptr; }

        /// @brief 加速構造の大きさを問い合わせるデバイス（ID3D12Device5。借用。保持し続けない。RayQuery を使えない GPU では nullptr）。
        [[nodiscard]] ID3D12Device5* GetRaytracingDevice() const { return m_raytracingDevice.Get(); }

        /// @brief メッシュシェーダー（メッシュシェーダーの段 1 以上）を使えるか（Initialize で問い合わせる。7b の輪郭線の技法 MeshShader が使う。
        ///        無い GPU では、輪郭線は頂点シェーダーのまま。起動の要件にはしない）。
        [[nodiscard]] bool IsMeshShaderSupported() const { return m_isMeshShaderSupported; }

        /// @brief ビデオメモリをシステムのメモリと共有する GPU（D3D12 の UMA。内蔵の GPU）か（Initialize で問い合わせる。Initialize の前と、問い合わせに
        ///        失敗したときは false）。RenderSystem が、遮蔽のカリングの既定を決めるのに使う（DOD-2 の ⑦ の H6）。
        [[nodiscard]] bool IsUnifiedMemoryArchitecture() const { return m_isUnifiedMemoryArchitecture; }

        /// @brief 選んだ GPU の名前（UTF-8。Initialize で DXGI のアダプターの説明から取る。Initialize の前は空。エディターの「この版について」が出す。エンジン化の E0b）。
        [[nodiscard]] const std::string& GetAdapterName() const { return m_adapterName; }

        /// @brief DXGI のメモリーの値（ローカルと非ローカルの予算と使用。IDXGIAdapter3::QueryVideoMemoryInfo。Backlog 13）。
        /// @return 取れなければ m_isAvailable が false（初めて失敗した時だけ、ファイルのログに Info を書く。Warn にはしない）。毎フレームは呼ばない（VRAM の窓は 0.5 秒ごと）
        [[nodiscard]] VideoMemoryInfo QueryVideoMemory();

        /// @brief 遅延解放の列の今の値と最大（VRAM の窓。Backlog 13）。主のスレッドだけ。
        [[nodiscard]] DeferredReleaseStats GetDeferredReleaseStats() const;

        /// @brief 見積もりの最大と、遅延解放の列の最大を、今の値に戻す（VRAM の窓の「最大を消す」）。主のスレッドだけ。
        void ResetGpuMemoryPeaks();

        /// @brief 選んだ GPU のベンダーの番号（DXGI のアダプターの説明の VendorId。Initialize の前は 0。性能と描画の回帰テストの run.json が書く）。
        [[nodiscard]] std::uint32_t GetAdapterVendorId() const { return m_adapterVendorId; }

        /// @brief 選んだ GPU のデバイスの番号（DeviceId。Initialize の前は 0）。
        [[nodiscard]] std::uint32_t GetAdapterDeviceId() const { return m_adapterDeviceId; }

        /// @brief ドライバーの版（UMD の版。"a.b.c.d"。取れなければ "unknown"。Initialize の前は空）。
        [[nodiscard]] const std::string& GetAdapterDriverVersion() const { return m_adapterDriverVersion; }

        /// @brief format の資源を sampleCount 個のサンプルの多重サンプル（MSAA）で作れるか（CheckFeatureSupport の D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS で、
        ///        標準の並び（品質 0）が 1 つ以上あるか。sampleCount が 1 なら true。9aa）。
        /// @note  深度は DSV の形式（D24_UNORM_S8_UINT など）で問い合わせる。RenderTarget::Create が作る前に確かめ、RenderSystem が起動のときに場面の的の数を調べる
        ///        （FW12-GPU-008 と同じ形）。初期化の前に呼ぶのはアサート（Release では false）。
        [[nodiscard]] bool IsMultisampleSupported(DXGI_FORMAT format, std::uint32_t sampleCount) const;

        /// @brief フレームの進みを見るフェンス（GPU の仕事を待つ所が使う）。
        [[nodiscard]] GpuFence& GetFence() { return m_fence; }
        [[nodiscard]] const GpuFence& GetFence() const { return m_fence; }

        /// @brief アップロードのリング（定数と動的な頂点を、毎フレーム切り出して書く。BeginFrame がこのフレームの区画の頭に戻す。借用）。
        [[nodiscard]] UploadRing& GetUploadRing() { return m_uploadRing; }

        /// @brief アップロードのリングのバッファ全体の生の SRV の枡の番号（スキンのメッシュシェーダーが、リングに写した頂点モーフの差分を Bindless で読む（7b）。
        ///        描く物のシェーダーが、物の表を読む（DOD-1 の ③）。読む位置は、リングの頭からのバイト（GetUploadRingByteOffset）。Initialize で 1 つ書き、Finalize で返す）。
        [[nodiscard]] std::uint32_t GetUploadRingSrvIndex() const { return m_uploadRingSrv.m_index; }

        /// @brief 物の表を置く GPU Upload Heap のリング（Backlog 15。状態が Active のときだけ。それ以外は nullptr で、物の表は GetUploadRing から切り出す。借用）。
        ///        今のリングと同じく、BeginFrame がフェンスを待った後に区画を頭に戻す。CPU からは書くだけにし、読み返さない。
        [[nodiscard]] UploadRing* FindObjectTableRing() { return m_objectTableRing.IsInitialized() ? &m_objectTableRing : nullptr; }
        [[nodiscard]] const UploadRing* FindObjectTableRing() const { return m_objectTableRing.IsInitialized() ? &m_objectTableRing : nullptr; }

        /// @brief FindObjectTableRing のリング全体の生の SRV の枡の番号と、切り出した物の GPU の番地をリングの頭からのバイトの位置にする口（リングが無いときはアサート）。
        [[nodiscard]] std::uint32_t GetObjectTableRingSrvIndex() const { return m_objectTableRingSrv.m_index; }
        [[nodiscard]] std::uint32_t GetObjectTableRingByteOffset(std::uint64_t gpuAddress) const {
            ENGINE_ASSERT(m_objectTableRing.IsInitialized(), "the object table ring is not created.");
            const std::uint64_t base = m_objectTableRing.GetResource()->GetGPUVirtualAddress();
            ENGINE_ASSERT(gpuAddress >= base && gpuAddress - base < m_objectTableRing.GetBytesPerFrame() * kFrameCount, "the address is not in the object table ring.");
            return static_cast<std::uint32_t>(gpuAddress - base);
        }

        /// @brief 物の表を GPU Upload Heap に置いているかの状態（Backlog 15。VRAM の窓に出す）と、GPU と OS が対応しているか（D3D12_FEATURE_D3D12_OPTIONS16）。
        [[nodiscard]] GpuUploadHeapState GetGpuUploadHeapState() const { return m_gpuUploadHeapState; }
        [[nodiscard]] bool IsGpuUploadHeapSupported() const { return m_isGpuUploadHeapSupported; }

        /// @brief リングから切り出した物の GPU の番地を、リングの頭からのバイトの位置にする（GetUploadRingSrvIndex の SRV で読む位置。リングは 4 GiB 未満なので
        ///        32 ビットに収まる（GraphicsDevice.cpp の static_assert）。リングの外の番地はアサート）。
        [[nodiscard]] std::uint32_t GetUploadRingByteOffset(std::uint64_t gpuAddress) const {
            ENGINE_ASSERT(m_uploadRing.IsInitialized(), "the upload ring is not created.");
            const std::uint64_t base = m_uploadRing.GetResource()->GetGPUVirtualAddress();
            ENGINE_ASSERT(gpuAddress >= base && gpuAddress - base < m_uploadRing.GetBytesPerFrame() * kFrameCount, "the address is not in the upload ring.");
            return static_cast<std::uint32_t>(gpuAddress - base);
        }

        /// @brief 読み込み時に既定のヒープへ写す部品（Mesh::Create と Texture（Create、CreateWritableR8、フレームの外の WriteR8Region）が使う。AssetManager::LoadModel は Begin / End でまとめる。借用。フレームの中では使わない（End が GPU を待つ）。フレームの中で呼ぶと Warn を出す）。
        [[nodiscard]] ResourceUploader& GetResourceUploader();

        /// @brief GPU がまだ使っているかもしれない物（資源、PSO）を、遅延解放の列に預ける（Mesh::Destroy などが使う）。
        /// @note  今のフレームの命令が参照しているかもしれないので、次に積むフェンスの値（このフレームの EndFrame の Signal）が完了するまで持ち、
        ///        BeginFrame がフェンスを待った後に手放す。D3D11 の「Release すれば終わり」の代わり。nullptr は無視する。
        ///        デバイスが落ちた後とフェンスを作る前は、列に入れず、Release もせずに Detach で捨てる（落ちたデバイスの物を Release しない。AbandonResources と同じ）。
        void ReleaseLater(Microsoft::WRL::ComPtr<IUnknown> object);

        /// @brief シェーダーから見えるディスクリプタヒープ（CBV_SRV_UAV。1 本。Texture の SRV などの固定の枡を貸す。借用）。
        [[nodiscard]] GpuDescriptorHeap& GetGpuDescriptorHeap() { return m_gpuDescriptorHeap; }

        /// @brief RTV と DSV の CPU だけのヒープ（RenderTarget が枡を借りる。借用）。枡は記録の時に読まれるので、返すのは即座でよい（Free）。
        [[nodiscard]] DescriptorAllocator& GetRtvAllocator() { return m_rtvAllocator; }
        [[nodiscard]] DescriptorAllocator& GetDsvAllocator() { return m_dsvAllocator; }

        /// @brief 借りた枡を、GPU が使い終わってから返す（ReleaseLater と同じ「次に積むフェンスの値」で預け、BeginFrame がフェンスを待った後に空き列に戻す）。空の枡は無視する。
        void FreeDescriptorLater(const GpuDescriptor& descriptor);

        /// @brief 今のフレームの番号（0〜kFrameCount-1。BeginFrame で決まる。フレームごとの資源の区画を選ぶのに使う）。
        [[nodiscard]] std::uint32_t GetFrameIndex() const { return m_frameIndex; }

        /// @brief BeginFrame と EndFrame の間か。
        [[nodiscard]] bool IsFrameOpen() const { return m_isFrameOpen; }

        /// @brief デバイスが落ちた（DXGI_ERROR_DEVICE_REMOVED か DXGI_ERROR_DEVICE_RESET）か。true なら描けない（Application が周回を抜ける）。
        [[nodiscard]] bool IsDeviceLost() const { return m_isDeviceLost; }

        /// @brief デバイスが落ちていないかを、フェンスの完了した値の印（UINT64_MAX）で確かめる（BeginFrame と同じ確かめ。落ちていれば理由を Error に出して
        ///        IsDeviceLost を true にする）。GPU の結果を待たずに読む所（GpuReadback::Poll）が、読む前に呼ぶ（Present の後から次の BeginFrame までに
        ///        落ちたデバイスは、ここで見ないと IsDeviceLost が false のままで、フェンスの印を「済んだ」と取り違える。9e4）。主のスレッドだけ。
        /// @return 落ちていれば true（もう落ちたと分かっているときも true）
        [[nodiscard]] bool PollDeviceLost();

        /// @brief VSync（Present を画面の更新に合わせるか）を切り替える（8d。次の Present から効く）。
        void SetVSyncEnabled(bool isEnabled) { m_isVSyncEnabled = isEnabled; }

        /// @brief VSync が入っているか（Initialize の GraphicsDeviceDesc の値か、SetVSyncEnabled の値）。
        [[nodiscard]] bool IsVSyncEnabled() const { return m_isVSyncEnabled; }

        /// @brief VSync のときに、画面の書き換えの何回に 1 回出すか（Present の同期の間隔）を変える（1〜kMaxPresentInterval に収める。次の Present から効く。
        ///        VSync を切っているときは使わない）。自動の切り替えは Application が PresentIntervalController で決めて、ここに渡す。
        void SetPresentInterval(std::uint32_t interval) { m_presentInterval = interval < 1u ? 1u : (interval > kMaxPresentInterval ? kMaxPresentInterval : interval); }

        /// @brief VSync のときの Present の同期の間隔（1 か 2。既定 1）。
        [[nodiscard]] std::uint32_t GetPresentInterval() const { return m_presentInterval; }

        static constexpr std::uint32_t kMaxPresentInterval = 2; ///< Present の同期の間隔の上限（settings.json の graphics.presentInterval と同じ）

        /// @brief 直近の EndFrame の Present の呼び出しにかかった時間（ms。Present の列が詰まっていると、ここで待つ）。フレームの CPU の仕事の時間から除く。
        [[nodiscard]] double GetLastPresentCallMilliseconds() const { return m_lastPresentCallMilliseconds; }

        /// @brief 待てるスワップチェーンで作ったか（GraphicsDeviceDesc::m_isFrameLatencyWaitable。作る時にしか変えられない。Backlog 14）。
        [[nodiscard]] bool IsFrameLatencyWaitable() const { return m_frameLatencyWaitableObject != nullptr; }

        /// @brief 待てるスワップチェーンの合図（IDXGISwapChain2::GetFrameLatencyWaitableObject。待てないときは nullptr）。Application が、周回の頭の入力を読む前に待つ。
        ///        GraphicsDevice が持ち、Finalize で閉じる（借用。閉じない）。
        [[nodiscard]] HANDLE GetFrameLatencyWaitableObject() const { return m_frameLatencyWaitableObject; }

        /// @brief 最大の先行フレーム数を変える（待てるスワップチェーンのときだけ。1〜kFrameCount に収める。次のフレームから効く）。
        /// @return 変えられたか（待てないとき、失敗したときは false。失敗は Error）
        bool SetMaxFrameLatency(std::uint32_t maxFrameLatency);

        /// @brief 最大の先行フレーム数（待てるスワップチェーンのときの値。待てないときは 0）。
        [[nodiscard]] std::uint32_t GetMaxFrameLatency() const { return m_frameLatencyWaitableObject != nullptr ? m_maxFrameLatency : 0; }

        /// @brief 直近の BeginFrame がフェンスで待った時間（ms。Backlog 14 の測り）。
        [[nodiscard]] double GetLastFenceWaitMilliseconds() const { return m_lastFenceWaitMilliseconds; }

        /// @brief 直近の EndFrame が積んだフレームの終わりのフェンスの値（0 はまだ無い）と、今済んでいる値（Backlog 14 の測り。落ちたデバイスでは UINT64_MAX）。
        [[nodiscard]] std::uint64_t GetLastFrameFenceValue() const { return m_fence.GetLastSignaledValue(); }
        [[nodiscard]] std::uint64_t GetCompletedFenceValue() const { return m_fence.IsInitialized() ? m_fence.GetCompletedValue() : 0; }

        /// @brief Present の数え（Backlog 14 の測り）。
        /// @param lastPresentCount      直近の Present の番号（IDXGISwapChain::GetLastPresentCount）
        /// @param displayedPresentCount 画面に出た Present の番号（GetFrameStatistics の PresentCount。取れなければ 0）
        /// @param syncQpc               その Present が画面に出た時刻（GetFrameStatistics の SyncQPCTime。取れなければ 0）
        /// @return 直近の番号が取れたか（GetFrameStatistics が取れないだけなら true で、displayedPresentCount が 0）
        [[nodiscard]] bool TryGetPresentStatistics(std::uint32_t& lastPresentCount, std::uint32_t& displayedPresentCount, std::int64_t& syncQpc) const;

        /// @brief ティアリングを許す旗（DXGI_FEATURE_PRESENT_ALLOW_TEARING）が使えるか（8d）。使える PC だけ、スワップチェーンを
        ///        DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING で作り（ResizeBuffers も同じ旗）、VSync を切った Present に DXGI_PRESENT_ALLOW_TEARING を付ける
        ///        （枠なしの窓で、画面の更新を待たずに出す）。使えない PC（古い Windows、一部のリモートの画面）では旗を付けない。
        [[nodiscard]] bool IsTearingSupported() const { return m_isTearingSupported; }

        /// @brief フレームのコマンドリストを閉じられなかった（記録に誤りがある）か。true なら描けない（BeginFrame が何もしない。Application が周回を抜ける）。
        /// @note  デバイスは落ちていないので、Finalize はふつうの道（GPU を待って Release する）。
        [[nodiscard]] bool HasFrameRecordingFailed() const { return m_hasFrameRecordingFailed; }

        /// @brief もう描けない（デバイスが落ちたか、フレームの記録が壊れた）か。Application の周回はこれで抜ける。
        [[nodiscard]] bool IsRenderingStopped() const { return m_isDeviceLost || m_hasFrameRecordingFailed; }

        [[nodiscard]] int GetWidth() const { return m_width; }
        [[nodiscard]] int GetHeight() const { return m_height; }

    private:
        /// @brief DXGI のファクトリ、アダプター（高性能の方）、デバイス、直接・計算・写しのキューを作る。Debug ではデバッグレイヤーの文の口も登録する。
        [[nodiscard]] bool CreateDeviceAndQueue();

        /// @brief 束ごと × フレームごとのコマンドアロケーター、束ごとのコマンドリスト、計算のキューの物、フェンス、リング、読み込みの写し、GPU の時間を作る。
        [[nodiscard]] bool CreateFrameResources();

        /// @brief 束のコマンドリストを開く（OpenCommandList の本体。BeginFrame が番号 0 に使う。フレームが開いているかは見ない）。
        [[nodiscard]] bool OpenCommandListSlot(std::uint32_t slot, bool isMainThreadList);

        /// @brief アップロードのリング全体の生の SRV を、シェーダーから見えるヒープから借りて書く（スキンのメッシュシェーダーが差分を読む。7b。ヒープを作った後に呼ぶ）。
        [[nodiscard]] bool CreateUploadRingView();

        /// @brief スワップチェーンを作る。
        [[nodiscard]] bool CreateSwapChain(HWND window);

        /// @brief スワップチェーンの旗（ティアリングを許す旗が使えれば DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING。作る時と ResizeBuffers で同じ値。8d）。
        [[nodiscard]] UINT GetSwapChainFlags() const;

        /// @brief 待てるスワップチェーンの最大の先行フレーム数を当て、合図を取る（CreateSwapChain の後。待てないときは何もしない。Backlog 14）。
        [[nodiscard]] bool SetupFrameLatencyWaitableObject();

        /// @brief GPU Upload Heap の対応を問い合わせ、頼まれていれば物の表の 2 本目のリングと SRV を作る（Initialize の最後。作れなくても初期化は失敗にしない。Backlog 15）。
        void CreateObjectTableRing();

        /// @brief 待てるスワップチェーンの合図を閉じる（Finalize と捨てる道）。
        void CloseFrameLatencyWaitableObject();

        /// @brief 裏のバッファの RTV と、深度バッファと DSV を作る。
        [[nodiscard]] bool CreateBackBufferResources();

        /// @brief 裏のバッファの参照と深度バッファを手放す（ResizeBuffers の前に要る。枡は返さない）。
        void DestroyBackBufferResources();

        /// @brief D3D12 か DXGI の呼び出しがデバイスの落ちたことを返したときの記録。理由を Error に出し（Debug では DRED の記録も）、IsDeviceLost を true にする。2 回目からは何もしない。
        /// @param result 落ちたことを返した呼び出しの戻り値（DXGI_ERROR_DEVICE_REMOVED、DXGI_ERROR_DEVICE_RESET、GetDeviceRemovedReason の値）
        void HandleDeviceRemoved(HRESULT result);

        /// @brief result がデバイスの落ちたこと（DXGI_ERROR_DEVICE_REMOVED か DXGI_ERROR_DEVICE_RESET）なら、HandleDeviceRemoved を呼んで true を返す。ほかの値なら何もせず false。
        [[nodiscard]] bool CheckDeviceRemoved(HRESULT result);

        /// @brief デバイスが落ちていないかを GetDeviceRemovedReason で確かめる（落ちていれば HandleDeviceRemoved を呼んで true）。Present を通らない道（Resize、Finalize）で使う。
        [[nodiscard]] bool CheckDeviceRemovedReason();

        /// @brief 落ちたデバイスの資源を、Release せずに全部捨てる（Finalize の、デバイスが落ちた後の道）。
        void AbandonResources();

#if ENGINE_DEBUG_TOOLS
        /// @brief デバッグレイヤー（と、設定が true なら GPU ベースの検証）を有効にする。デバイスを作る前に呼ぶ。取れなければ Warn を出して続ける。
        void EnableDebugLayer(bool isGpuBasedValidationEnabled);

        /// @brief デバッグレイヤーの文を Logger に流す口を登録する（ID3D12InfoQueue1）。デバッガーが付いていれば、ERROR と CORRUPTION で止める。
        void RegisterDebugLayerMessageCallback();

        /// @brief RegisterDebugLayerMessageCallback で登録した口を外す。
        void UnregisterDebugLayerMessageCallback();

        /// @brief DRED（デバイスが落ちたときの記録。自動のパンくず、ページフォールト、パンくずの文脈（マーカーの名前））を有効にする。デバイスを作る前に呼ぶ。
        void EnableDeviceRemovedExtendedData();

        /// @brief デバイスが落ちた後に、DRED の記録（コマンドリストごとに、最後に終わった命令の前後と、ページフォールトの番地と資源）を Error に出す。
        void LogDeviceRemovedExtendedData();

        /// @brief 生き残っている D3D12 のオブジェクトを、デバッガーの出力の窓に報告する（ID3D12DebugDevice::ReportLiveDeviceObjects。Finalize の最後）。
        /// @note  コールバックを外した後に呼ぶので、Logger には流れない。デバイス自身の 1 行は必ず残る（報告の口がデバイスを参照するため）。
        void ReportLiveDeviceObjects();

        /// @brief デバッグレイヤーの文を受けて Logger に出す（CORRUPTION と ERROR は Error、WARNING は Warn。INFO と MESSAGE は出さない）。
        static void __stdcall OnDebugLayerMessage(D3D12_MESSAGE_CATEGORY category, D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id, LPCSTR description, void* context);
#endif

        Microsoft::WRL::ComPtr<IDXGIFactory6> m_factory;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> m_adapter;
        bool m_hasLoggedVideoMemoryFailure = false; ///< QueryVideoMemory の失敗をファイルのログに書いたか（1 回だけ書く）
        std::string m_adapterName;           ///< 選んだ GPU の名前（UTF-8）
        std::uint32_t m_adapterVendorId = 0; ///< 選んだ GPU のベンダーの番号
        std::uint32_t m_adapterDeviceId = 0; ///< 選んだ GPU のデバイスの番号
        std::string m_adapterDriverVersion;  ///< ドライバーの版（UMD の版）
        Microsoft::WRL::ComPtr<ID3D12Device> m_device;
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_commandQueue;
        Microsoft::WRL::ComPtr<IDXGISwapChain3> m_swapChain;
        Microsoft::WRL::ComPtr<ID3D12Device5> m_raytracingDevice; ///< m_device の ID3D12Device5（DXR の段 1.1 以上のときだけ。無ければ空。7c）

        /// @brief 記録の束 1 つ（コマンドリスト 1 本と、フレームごとのアロケーター。7d の ③）。
        struct CommandListSlot {
            Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_list;                             ///< 1 本を全部のフレームで使い回す（Reset に渡すアロケーターがフレームごとに変わる）
            Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> m_list4;                           ///< m_list の ID3D12GraphicsCommandList4（RayQuery を使える GPU だけ。7c）
            Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList6> m_list6;                           ///< m_list の ID3D12GraphicsCommandList6（メッシュシェーダーの段 1 以上のときだけ。7b）
            std::array<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>, kFrameCount> m_allocators; ///< フレームごと（GPU が使い終わるまで Reset できない）
            bool m_isOpen = false;                                                                ///< OpenCommandList から CloseCommandList の間
            bool m_isRecordedThisFrame = false;                                                   ///< このフレームに開いたか（閉じた後も true。EndFrame が出す束）
        };
        std::array<CommandListSlot, kCommandListSlotCount> m_commandListSlots; ///< 記録の束（番号 0 は主の束。BeginFrame が開く）
        std::uint32_t m_mainCommandListSlot = 0;                               ///< 主のスレッドの今のリストの束（GetCommandList が返す）
        std::array<TrackedResource, kFrameCount> m_backBuffers;                ///< スワップチェーンの裏のバッファ（番号ごと。作った直後と Present の後は PRESENT）
        std::array<DescriptorHandle, kFrameCount> m_backBufferRtvs;            ///< 裏のバッファの RTV（番号ごと。Resize でも枡は使い回す）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_depthBuffer;
        DescriptorHandle m_depthDsv;
        DescriptorAllocator m_rtvAllocator;                                                          ///< RTV のヒープ（裏のバッファと、描く先の的が使う）
        DescriptorAllocator m_dsvAllocator;                                                          ///< DSV のヒープ（深度バッファと、深度を持つ的が使う）
        GpuDescriptorHeap m_gpuDescriptorHeap;                                                       ///< シェーダーから見える CBV_SRV_UAV のヒープ（固定の枡。BeginFrame で SetDescriptorHeaps。FreeDescriptorLater で返す）
        ResourceStateTracker m_resourceStateTracker;                                                 ///< 遷移のバリアの列（裏のバッファと描く先の的。描く先を置くときと Flush で出す）
        GpuFence m_fence;                                                                            ///< フレームの進み（EndFrame が積み、BeginFrame が待つ）
        UploadRing m_uploadRing;                                                                     ///< アップロードのリング（区画は kFrameCount 個。BeginFrame が、フェンスを待った後に区画を戻す）
        ResourceUploader m_resourceUploader;                                                         ///< 読み込み時の既定のヒープへの写し（写しのキューに出す。自分のリスト 2 本と写しのフェンスを持つ）
        DeferredReleaseQueue m_deferredReleases;                                                     ///< 遅延解放の列（ReleaseLater で預け、BeginFrame がフェンスを待った後に手放す）
        GpuDescriptor m_uploadRingSrv;                                                               ///< アップロードのリングのバッファ全体の生の SRV（スキンのメッシュシェーダーが差分を読む。7b）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_readbackBuffer;                                     ///< 読み戻しのヒープのバッファ（RequestReadback で作り、TryReadBackBuffer が読んだ後に手放す）
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT m_readbackFootprint{};                                    ///< 読み戻しのバッファの中の写した絵の並び（幅、高さ、256 の倍数の行の間隔）
        std::uint64_t m_readbackTotalBytes = 0;                                                      ///< 読み戻しのバッファの大きさ（Map で読む範囲）
        std::uint64_t m_readbackFenceValue = 0;                                                      ///< 写す命令を含むフレームの EndFrame で積んだ値（TryReadBackBuffer が待つ。0 はまだ積んでいない）
        bool m_isReadbackRecorded = false;                                                           ///< このフレームに写す命令を記録したか（EndFrame がフェンスの値を覚え、TryReadBackBuffer が読んで消す）
        GpuTimestampQueries m_timestampQueries;                                                      ///< 直接のリストの GPU の時間（タイムスタンプのクエリ。組ごとの区画。BeginFrame が読み、EndFrame が写す。7d）
        std::vector<GpuTimingResult> m_completedGpuTimings;                                          ///< 同じ番号の組を最後に使ったフレームの GPU の時間の結果（直接と計算。BeginFrame で読む）
        std::optional<std::uint32_t> m_frameGpuSection;                                              ///< このフレームのフレーム全体の区切り（BeginFrame で始め、EndFrame で終える）
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_copyQueue;                                      ///< 写しのキュー（7d の ④。ResourceUploader が読み込みの写しを出す。直接のキューが GPU 側で待つ）
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_computeQueue;                                   ///< 計算のキュー（7d の ②。スキンの計算と加速構造の作成を出す。直接のキューが GPU 側で待つ）
        std::array<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>, kFrameCount> m_computeAllocators; ///< 計算のリストの組ごとのアロケーター（番号は直接の組と同じ。直接 N が計算 N を待つので、BeginFrame の待ちで足りる）
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_computeCommandList;                      ///< 計算のリスト 1 本（COMPUTE の種類。Dispatch、加速構造、計算で使える遷移だけ）
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> m_computeCommandList4;                    ///< m_computeCommandList の 4 の口（加速構造を作る。RayQuery を使えない GPU では空）
        GpuFence m_computeFence;                                                                     ///< 計算のキューの進み（SubmitCompute が積み、EndFrame が直接のキューに GPU 側で待たせる）
        GpuTimestampQueries m_computeTimestampQueries;                                               ///< 計算のリストの GPU の時間（組ごとの区画。直接の物と別のキューなので別に持つ）
        std::uint64_t m_computeFenceValueThisFrame = 0;                                              ///< このフレームに SubmitCompute が積んだ値（0 なら出していない。EndFrame が待たせる）
        std::optional<std::uint32_t> m_computeGpuSection;                                            ///< 計算のリスト全体の区切り（OpenComputeCommandList で始め、SubmitCompute で終える）
        bool m_isComputeCommandListOpen = false;                                                     ///< OpenComputeCommandList と SubmitCompute の間か
        std::array<std::uint64_t, kFrameCount> m_frameFenceValues{};                                 ///< 組ごとの、最後に使ったフレームの EndFrame で積んだ値（BeginFrame がこれを待つ）
        std::uint32_t m_frameIndex = 0;
        int m_width = 0;
        int m_height = 0;
        bool m_isVSyncEnabled = true;
        bool m_isGpuUploadHeapRequested = false;                         ///< 物の表を GPU Upload Heap に置くか（GraphicsDeviceDesc の値。Backlog 15）
        bool m_isGpuUploadHeapSupported = false;                         ///< GPU と OS が GPU Upload Heap に対応しているか（OPTIONS16）
        GpuUploadHeapState m_gpuUploadHeapState = GpuUploadHeapState::Off; ///< 物の表の置き場所の状態
        UploadRing m_objectTableRing;                                    ///< 物の表の GPU Upload Heap のリング（Active のときだけ作る）
        GpuDescriptor m_objectTableRingSrv;                              ///< そのリング全体の生の SRV（Finalize で返す）
        bool m_isFrameLatencyWaitableRequested = false; ///< 待てるスワップチェーンで作るか（Initialize の GraphicsDeviceDesc の値。Backlog 14）
        std::uint32_t m_maxFrameLatency = 1;            ///< 最大の先行フレーム数（待てるときだけ使う）
        HANDLE m_frameLatencyWaitableObject = nullptr;  ///< 待てるスワップチェーンの合図（Finalize で閉じる）
        double m_lastFenceWaitMilliseconds = 0.0;       ///< 直近の BeginFrame がフェンスで待った時間（ms）
        double m_lastPresentCallMilliseconds = 0.0;     ///< 直近の EndFrame の Present の呼び出しの時間（ms）
        std::uint32_t m_presentInterval = 1;            ///< VSync のときの Present の同期の間隔（1〜kMaxPresentInterval）
        bool m_isTearingSupported = false; ///< ティアリングを許す旗が使えるか（作る時・ResizeBuffers・Present の 3 か所の旗を、この 1 つから決める。8d）
        bool m_isFrameOpen = false;
        std::thread::id m_mainThread;                         ///< Initialize を呼んだスレッド（遅延解放と枡の貸し借りを許すのはこのスレッドだけ。7d の ③）
        std::atomic<bool> m_isDeviceLost{ false };            ///< デバイスが落ちた（ワーカーのスレッドが開く束の Reset の失敗でも立つので atomic。7d の ③）
        std::atomic<bool> m_hasFrameRecordingFailed{ false }; ///< 束のリストの Close が失敗した（それ以降は BeginFrame が Reset を呼ばない。ワーカーが閉じる束でも立つので atomic）
        bool m_isUnifiedMemoryArchitecture = false;           ///< ビデオメモリを共有する GPU か（D3D12_FEATURE_ARCHITECTURE の UMA。DOD-2 の ⑦ の H6）
        bool m_isMeshShaderSupported = false;                 ///< メッシュシェーダーの段が 1 以上で、ID3D12GraphicsCommandList6 の口も取れた（7b）
#if ENGINE_DEBUG_TOOLS
        bool m_isDebugLayerEnabled = false;
        DWORD m_messageCallbackCookie = 0; ///< RegisterMessageCallback の登録の印（0 なら登録していない）
#endif
    };
} // namespace Engine
