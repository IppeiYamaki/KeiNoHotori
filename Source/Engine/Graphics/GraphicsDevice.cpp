#include "Engine/Graphics/GraphicsDevice.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GpuMarkerBlob.h"
#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

// Direct3D 12（d3d12.dll）と DXGI（dxgi.dll）。D3D12CreateDevice と CreateDXGIFactory2 を呼ぶのはこのファイルだけなので、ここでリンクする
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

namespace Engine {
    namespace {
        constexpr D3D_FEATURE_LEVEL kMinimumFeatureLevel = D3D_FEATURE_LEVEL_11_0;
        constexpr std::uint32_t kRtvHeapCapacity = 64;                ///< 裏のバッファ kFrameCount 枚と、描く先の的（影、場面、ブルームの段、FXAA の中間）の分
        constexpr std::uint32_t kDsvHeapCapacity = 16;                ///< 深度バッファと、深度を持つ的の分
        constexpr std::uint32_t kGpuDescriptorHeapCapacity = 4096;    ///< シェーダーから見える枡の数（テクスチャの SRV、的の SRV、ImGui の字と縮小の分。空きが 2 割を切ると Warn）
        constexpr std::uint64_t kObjectTableRingBytesPerFrame = 8u << 20; ///< 物の表の GPU Upload Heap のリングの 1 フレームの区画（8 MiB × 3 組。描く要求 1 つ 80 バイトで約 10 万個分。溢れたフレームは今のリングから切り出す。Backlog 15）
        constexpr std::uint64_t kUploadRingBytesPerFrame = 16u << 20; ///< アップロードのリングの 1 フレームの区画（16 MiB × 3 組。DOD-1 の ③ で 4 MiB から上げた。物の表（描く要求 1 つ 80 バイト。1 万個で約 0.8 MB）、定数、骨の行（スキンの要求を描くパスごとに 48 KB）、頂点モーフの差分、デバッグの線（最大 3.5 MB）、粒（P-3）、スプライト（T-2）の分。Debug で 2 つの視点を描くフレーム（8c-2）は、定数と骨の行を視点の数だけ使い、線は 1 回分を使い回す。メインの視点の粒・スプライト・線は、編集用の視点の分を残して入る分だけ描く）
        // リング全体の位置を 32 ビットで渡す（MeshletCB の差分の位置（7b）と、b1 の物の表の頭（DOD-1 の ③）。GetUploadRingByteOffset）ので、リングは 4 GiB 未満にする
        static_assert(kUploadRingBytesPerFrame * GraphicsDevice::kFrameCount <= std::numeric_limits<std::uint32_t>::max(), "the upload ring must fit in 32-bit byte offsets.");

        /// @brief HRESULT をログの 0x{:08X} の形に出すための値。
        [[nodiscard]] unsigned int ToLogValue(HRESULT result) { return static_cast<unsigned int>(result); }

        /// @brief GPU のマーカーの区切りの始まりの印を、コマンドリストに積む（PIX の旧来の blob。GpuMarkerBlob.h。終わりは EndEvent）。
        /// @note  印の入れ物はスタックに置く（D3D12 のランタイムは、BeginEvent が呼ばれた時点で中身を写す。WinPixEventRuntime の pix3.h も同じ形で渡していた）。
        void BeginGpuEvent(ID3D12GraphicsCommandList* commandList, const wchar_t* name) {
            GpuMarkerBlob::Buffer buffer;
            const std::uint32_t size = GpuMarkerBlob::EncodeBeginEvent(buffer, name);
            commandList->BeginEvent(GpuMarkerBlob::kMetadata, buffer.data(), size);
        }

        /// @brief デバイスが FW12 の要件（SM 6.6 の DXIL と ResourceDescriptorHeap、資源の結び付けの段 3。FW12-GPU-007）を満たすか。
        /// @return 満たせば空。満たさなければ、足りない物の 1 行の英文
        [[nodiscard]] std::string DescribeMissingDeviceRequirement(ID3D12Device* device) {
            // 問い合わせたシェーダーモデルより高い物に対応していれば、問い合わせた値のまま返る
            D3D12_FEATURE_DATA_SHADER_MODEL shaderModel{ D3D_SHADER_MODEL_6_6 };
            if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof(shaderModel))) || shaderModel.HighestShaderModel < D3D_SHADER_MODEL_6_6) {
                return "shader model 6.6 is not supported";
            }
            D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
            if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))) || options.ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3) {
                return "resource binding tier 3 is not supported";
            }
            return std::string();
        }

        /// @brief 一番高い機能レベルとシェーダーモデルの、ログの 1 行の文（9e4b。起動のときの機器の情報。"Feature level 12_2, shader model 6.8."）。
        [[nodiscard]] std::string DescribeDeviceCapabilities(ID3D12Device* device) {
            static constexpr std::array<D3D_FEATURE_LEVEL, 5> kFeatureLevels = { D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1,
                D3D_FEATURE_LEVEL_11_0 };
            D3D12_FEATURE_DATA_FEATURE_LEVELS levels{};
            levels.NumFeatureLevels = static_cast<UINT>(kFeatureLevels.size());
            levels.pFeatureLevelsRequested = kFeatureLevels.data();
            const bool hasLevel = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof(levels)));
            // 知らない版を問うと E_INVALIDARG になる（古いランタイム）ので、SDK が知る一番高い版から下げて問う。対応していれば、問うた版より低い一番高い版が返る
            D3D12_FEATURE_DATA_SHADER_MODEL shaderModel{};
            bool hasShaderModel = false;
            for (int model = static_cast<int>(D3D_HIGHEST_SHADER_MODEL); model >= static_cast<int>(D3D_SHADER_MODEL_6_6) && !hasShaderModel; --model) {
                shaderModel.HighestShaderModel = static_cast<D3D_SHADER_MODEL>(model);
                hasShaderModel = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof(shaderModel)));
            }
            const auto level = static_cast<unsigned int>(levels.MaxSupportedFeatureLevel);
            const auto model = static_cast<unsigned int>(shaderModel.HighestShaderModel);
            return std::format("Feature level {}, shader model {}.", hasLevel ? std::format("{}_{}", (level >> 12) & 0xF, (level >> 8) & 0xF) : std::string("unknown"),
                hasShaderModel ? std::format("{}.{}", model >> 4, model & 0xF) : std::string("unknown"));
        }

        /// @brief 使わなかったほかのアダプター（ソフトウェアの物を除く）の名前の、ログの 1 行の文（9e4b。内蔵の GPU を選んだかどうかを見分ける。無ければ空）。
        ///        同じ名前は 1 つにまとめる（ハイブリッドの PC では、同じ GPU が LUID を替えて 2 回並ぶことがある）。
        [[nodiscard]] std::string DescribeOtherAdapters(IDXGIFactory6* factory, LUID usedLuid) {
            std::vector<std::string> names;
            for (UINT index = 0;; ++index) {
                Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
                if (FAILED(factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(adapter.GetAddressOf())))) {
                    break;
                }
                DXGI_ADAPTER_DESC1 desc{};
                if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 ||
                    (desc.AdapterLuid.LowPart == usedLuid.LowPart && desc.AdapterLuid.HighPart == usedLuid.HighPart)) {
                    continue;
                }
                std::string name = WideToUtf8(desc.Description);
                if (std::find(names.begin(), names.end(), name) == names.end()) {
                    names.push_back(std::move(name));
                }
            }
            if (names.empty()) {
                return std::string();
            }
            std::string text = "Other adapters (not used): ";
            for (std::size_t index = 0; index < names.size(); ++index) {
                text += index == 0 ? "" : ", ";
                text += names[index];
            }
            text += ".";
            return text;
        }

        /// @brief DXR の段の名前（ログ用。"1.1" など。無ければ "none"）。
        [[nodiscard]] std::string ToRaytracingTierName(D3D12_RAYTRACING_TIER tier) {
            const int value = static_cast<int>(tier);
            return value == 0 ? std::string("none") : std::format("{}.{}", value / 10, value % 10);
        }

        /// @brief メッシュシェーダーの段の名前（ログ用。"1"。無ければ "none"。値は DXR の段と同じく 10 倍で持つ）。
        [[nodiscard]] std::string ToMeshShaderTierName(D3D12_MESH_SHADER_TIER tier) {
            const int value = static_cast<int>(tier);
            return value == 0 ? std::string("none") : std::format("{}", value / 10);
        }

#if ENGINE_DEBUG_TOOLS
        constexpr UINT kDredContextOperations = 8; ///< DRED の記録で、最後に終わった命令の前後に出す命令の数

        /// @brief DRED の名前（nullptr のことがある）を UTF-8 にする。
        [[nodiscard]] std::string ToUtf8OrEmpty(const wchar_t* text) { return text != nullptr ? WideToUtf8(text) : std::string(); }

        /// @brief DRED のパンくずの命令の名前（よく出る物だけ。ほかは番号）。
        [[nodiscard]] std::string GetBreadcrumbOperationName(D3D12_AUTO_BREADCRUMB_OP operation) {
            switch (operation) {
            case D3D12_AUTO_BREADCRUMB_OP_SETMARKER:                return "SetMarker";
            case D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT:               return "BeginEvent";
            case D3D12_AUTO_BREADCRUMB_OP_ENDEVENT:                 return "EndEvent";
            case D3D12_AUTO_BREADCRUMB_OP_DRAWINSTANCED:            return "DrawInstanced";
            case D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED:     return "DrawIndexedInstanced";
            case D3D12_AUTO_BREADCRUMB_OP_EXECUTEINDIRECT:          return "ExecuteIndirect";
            case D3D12_AUTO_BREADCRUMB_OP_DISPATCH:                 return "Dispatch";
            case D3D12_AUTO_BREADCRUMB_OP_COPYBUFFERREGION:         return "CopyBufferRegion";
            case D3D12_AUTO_BREADCRUMB_OP_COPYTEXTUREREGION:        return "CopyTextureRegion";
            case D3D12_AUTO_BREADCRUMB_OP_COPYRESOURCE:             return "CopyResource";
            case D3D12_AUTO_BREADCRUMB_OP_RESOLVESUBRESOURCE:       return "ResolveSubresource";
            case D3D12_AUTO_BREADCRUMB_OP_CLEARRENDERTARGETVIEW:    return "ClearRenderTargetView";
            case D3D12_AUTO_BREADCRUMB_OP_CLEARUNORDEREDACCESSVIEW: return "ClearUnorderedAccessView";
            case D3D12_AUTO_BREADCRUMB_OP_CLEARDEPTHSTENCILVIEW:    return "ClearDepthStencilView";
            case D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER:          return "ResourceBarrier";
            case D3D12_AUTO_BREADCRUMB_OP_EXECUTEBUNDLE:            return "ExecuteBundle";
            case D3D12_AUTO_BREADCRUMB_OP_PRESENT:                  return "Present";
            case D3D12_AUTO_BREADCRUMB_OP_RESOLVEQUERYDATA:         return "ResolveQueryData";
            case D3D12_AUTO_BREADCRUMB_OP_BEGINSUBMISSION:          return "BeginSubmission";
            case D3D12_AUTO_BREADCRUMB_OP_ENDSUBMISSION:            return "EndSubmission";
            case D3D12_AUTO_BREADCRUMB_OP_DISPATCHRAYS:             return "DispatchRays";
            case D3D12_AUTO_BREADCRUMB_OP_DISPATCHMESH:             return "DispatchMesh";
            case D3D12_AUTO_BREADCRUMB_OP_BARRIER:                  return "Barrier";
            case D3D12_AUTO_BREADCRUMB_OP_BEGIN_COMMAND_LIST:       return "BeginCommandList";
            default:                                                return std::format("Operation{}", static_cast<int>(operation));
            }
        }
#endif
    } // namespace

    GraphicsDevice::~GraphicsDevice() { Finalize(); }

    bool GraphicsDevice::Initialize(const GraphicsDeviceDesc& desc) {
        if (m_device) {
            return true;
        }
        if (desc.m_window == nullptr || desc.m_width <= 0 || desc.m_height <= 0) {
            ENGINE_LOG_ERROR("failed: GraphicsDeviceDesc is invalid (the window is null or the size is not positive).");
            return false;
        }
        m_width = desc.m_width;
        m_height = desc.m_height;
        m_isVSyncEnabled = desc.m_isVSyncEnabled;
        m_isFrameLatencyWaitableRequested = desc.m_isFrameLatencyWaitable;
        m_isGpuUploadHeapRequested = desc.m_isGpuUploadHeapEnabled;
        m_maxFrameLatency = std::clamp<std::uint32_t>(desc.m_maxFrameLatency, 1u, kFrameCount);
        m_mainThread = std::this_thread::get_id();
        m_isDeviceLost = false;
        m_hasFrameRecordingFailed = false;
#if ENGINE_DEBUG_TOOLS
        // DRED とデバッグレイヤーは、デバイスを作る前に有効にする（後からは効かない）
        EnableDeviceRemovedExtendedData();
        if (desc.m_isDebugLayerEnabled) {
            EnableDebugLayer(desc.m_isGpuBasedValidationEnabled);
        }
        else {
            ENGINE_LOG_INFO("D3D12 debug layer is off (set FW12_D3D12_DEBUG_LAYER=1 to enable it in the Development configuration).");
        }
#endif
        // 作る順: デバイスとキュー → アロケーター・コマンドリスト・フェンス・リング → スワップチェーン（キューが要る）→ RTV と DSV のヒープ → シェーダーから見えるヒープ →
        // リングの SRV（ヒープが要る）→ 裏のバッファと深度バッファ
        if (!CreateDeviceAndQueue() || !CreateFrameResources() || !CreateSwapChain(desc.m_window) || !SetupFrameLatencyWaitableObject() ||
            !m_rtvAllocator.Initialize(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kRtvHeapCapacity, L"RtvHeap") ||
            !m_dsvAllocator.Initialize(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kDsvHeapCapacity, L"DsvHeap") ||
            !m_gpuDescriptorHeap.Initialize(m_device.Get(), kGpuDescriptorHeapCapacity, L"GpuDescriptorHeap") || !CreateUploadRingView() || !CreateBackBufferResources()) {
            Finalize();
            return false;
        }
        CreateObjectTableRing(); // 作れなくても今のリングで動く（Backlog 15）
        return true;
    }

    void GraphicsDevice::Finalize() {
        if (m_isFrameOpen) {
            // 開いたままのリストは閉じるだけ（キューには出さない）
            for (CommandListSlot& slot : m_commandListSlots) {
                if (slot.m_isOpen) {
                    (void)slot.m_list->Close();
                    slot.m_isOpen = false;
                }
            }
            m_isFrameOpen = false;
        }
        if (m_isComputeCommandListOpen) {
            (void)m_computeCommandList->Close(); // 同じく、出さない
            m_isComputeCommandListOpen = false;
        }
        // 最後のフレームの実行中に落ちた（Present を通らずに終えた）場合も、捨てる道に入れる
        if (!m_isDeviceLost && m_device) {
            (void)CheckDeviceRemovedReason();
        }
        if (m_isDeviceLost) {
            // 落ちたデバイスに出した命令（実行されない）が参照する資源を Release すると、デバッグレイヤーが #921 を出し、ランタイムの中で落ちることがある。
            // 待っても終わらないので、何も Release せずに捨てる（プロセスはこの後に終わる）
            AbandonResources();
            return;
        }
        // GPU がまだ使っている資源を手放すと壊れるので、先に全部待つ
        WaitForGpu();
        if (m_isDeviceLost) {
            // 最後の待ちの間に落ちた（WaitForGpu が見つけて Error を出してある）。上と同じく、何も Release せずに捨てる
            AbandonResources();
            return;
        }
        m_readbackBuffer.Reset(); // 読まないまま終える読み戻し（無い見込み）も、GPU は待った後なので手放してよい
        m_isReadbackRecorded = false;
        m_readbackFenceValue = 0;
        m_timestampQueries.Finalize(); // 同じく、GPU は待った後
        m_computeTimestampQueries.Finalize();
        m_completedGpuTimings.clear();
        m_frameGpuSection.reset();
        m_computeGpuSection.reset();
        m_computeFenceValueThisFrame = 0;
        DestroyBackBufferResources();
        m_backBufferRtvs.fill(DescriptorHandle{});
        m_depthDsv = DescriptorHandle{};
        m_dsvAllocator.Finalize();
        m_rtvAllocator.Finalize();
        FreeDescriptorLater(m_uploadRingSrv);
        m_uploadRingSrv = GpuDescriptor{};
        FreeDescriptorLater(m_objectTableRingSrv);
        m_objectTableRingSrv = GpuDescriptor{};
        m_gpuDescriptorHeap.CollectAllFreed(); // GPU は全部待った後なので、返す予約の枡を全部戻してよい（この後ヒープごと手放す）
        m_gpuDescriptorHeap.Finalize();
        m_deferredReleases.CollectAll(); // GPU は全部待った後なので、預かっている物を全部手放してよい
        m_resourceUploader.Finalize();
        m_uploadRing.Finalize(); // Unmap して手放す
        m_objectTableRing.Finalize();
        m_gpuUploadHeapState = GpuUploadHeapState::Off;
        m_isGpuUploadHeapSupported = false;
        m_fence.Finalize();
        m_computeFence.Finalize();
        m_frameFenceValues.fill(0);
        m_isMeshShaderSupported = false;
        m_isUnifiedMemoryArchitecture = false;
        m_isTearingSupported = false;
        m_raytracingDevice.Reset(); // 生き残りの報告（ReportLiveDeviceObjects）より前に、デバイスの参照を 1 つ減らす
        for (CommandListSlot& slot : m_commandListSlots) {
            slot.m_list6.Reset();
            slot.m_list4.Reset();
            slot.m_list.Reset();
            for (Microsoft::WRL::ComPtr<ID3D12CommandAllocator>& allocator : slot.m_allocators) {
                allocator.Reset();
            }
            slot.m_isOpen = false;
            slot.m_isRecordedThisFrame = false;
        }
        m_mainCommandListSlot = 0;
        m_computeCommandList4.Reset();
        m_computeCommandList.Reset();
        for (Microsoft::WRL::ComPtr<ID3D12CommandAllocator>& allocator : m_computeAllocators) {
            allocator.Reset();
        }
        CloseFrameLatencyWaitableObject();
        // スワップチェーンはキューを参照しているので、キューより先に手放す
        m_swapChain.Reset();
        m_commandQueue.Reset();
        m_computeQueue.Reset();
        m_copyQueue.Reset();
#if ENGINE_DEBUG_TOOLS
        // コールバックを外してから報告する（報告の文を Logger の Warn に数えない）
        UnregisterDebugLayerMessageCallback();
        ReportLiveDeviceObjects();
#endif
        m_device.Reset();
        m_adapter.Reset();
        m_factory.Reset();
        m_frameIndex = 0;
        m_width = 0;
        m_height = 0;
        m_isDeviceLost = false;
        m_hasFrameRecordingFailed = false;
    }

    bool GraphicsDevice::Resize(int width, int height) {
        if (!m_swapChain || width <= 0 || height <= 0 || m_isDeviceLost) {
            return false;
        }
        if (m_isFrameOpen) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::Resize is called between BeginFrame and EndFrame.");
            return false;
        }
        // 落ちたデバイスの裏のバッファを手放す前に、落ちていないかを見る（落ちていれば、Finalize の捨てる道に任せる）
        if (CheckDeviceRemovedReason()) {
            return false;
        }
        // ResizeBuffers は、裏のバッファへの参照が全部無くなり、GPU が使い終わっていないと失敗する（D3D11 ではドライバーが待っていた）
        WaitForGpu();
        if (m_isDeviceLost) {
            return false; // 待っている間に落ちた（Error は WaitForGpu が出してある。裏のバッファは Finalize の捨てる道に任せる）
        }
        DestroyBackBufferResources();
        // 旗は作った時と同じ（ティアリングを許すか。違うと DXGI の誤りになる。8d）
        const HRESULT result = m_swapChain->ResizeBuffers(kFrameCount, static_cast<UINT>(width), static_cast<UINT>(height), kBackBufferFormat, GetSwapChainFlags());
        if (FAILED(result)) {
            if (!CheckDeviceRemoved(result)) {
                ENGINE_LOG_ERROR(std::format("failed: IDXGISwapChain::ResizeBuffers (hr=0x{:08X}).", ToLogValue(result)));
            }
            return false;
        }
        m_width = width;
        m_height = height;
        if (!CreateBackBufferResources()) {
            // 途中まで作った物を手放し、「裏のバッファが無い」状態にそろえる（BeginFrame が見分けて、手放した深度バッファを指す古い DSV を使わない）
            DestroyBackBufferResources();
            return false;
        }
        return true;
    }

    void GraphicsDevice::BeginFrame(const std::array<float, 4>& clearColor) {
        ENGINE_ASSERT(m_swapChain != nullptr, "GraphicsDevice is not initialized.");
        // 閉じられなかったリストは Reset も失敗し続けるので、記録が壊れた後は開かない（Error は EndFrame が 1 回だけ出してある）
        if (!m_swapChain || m_isDeviceLost || m_hasFrameRecordingFailed) {
            return;
        }
        if (m_isFrameOpen) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::BeginFrame is called again before EndFrame.");
            return;
        }
        m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
        if (!m_backBuffers[m_frameIndex].m_resource || !m_depthBuffer) {
            return; // Resize が失敗した後（Error は Resize の中で出してある。次の Resize が成功するまで描かない）
        }
        // この番号の組を最後に使ったフレームの GPU の仕事が終わるまで待つ（終わる前にアロケーターを Reset すると、デバッグレイヤーが誤りを出し、絵が壊れる）
        // 待った時間を測る（フレームの流れの窓。Backlog 14）
        LARGE_INTEGER waitStart{};
        LARGE_INTEGER waitEnd{};
        LARGE_INTEGER frequency{};
        (void)::QueryPerformanceCounter(&waitStart);
        m_fence.Wait(m_frameFenceValues[m_frameIndex]);
        (void)::QueryPerformanceCounter(&waitEnd);
        (void)::QueryPerformanceFrequency(&frequency);
        m_lastFenceWaitMilliseconds =
            frequency.QuadPart > 0 ? static_cast<double>(waitEnd.QuadPart - waitStart.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart) : 0.0;
        // 落ちたデバイスでは、フェンスの完了した値が UINT64_MAX になる（Present を通らずに落ちた場合は、ここで初めて分かる）。
        // その印のときは、預かった物を Release せずに落ちた道へ入る（遅延解放の列は AbandonResources で捨てる）
        const std::uint64_t completedValue = m_fence.GetCompletedValue();
        if (completedValue == UINT64_MAX && CheckDeviceRemovedReason()) {
            return;
        }
        // この組の区画を使ったフレームの GPU の仕事は終わったので、リングの区画を頭に戻す（前のフレームの定数と頂点を上書きしてよい）
        m_uploadRing.NewFrame(m_frameIndex);
        if (m_objectTableRing.IsInitialized()) {
            m_objectTableRing.NewFrame(m_frameIndex); // 物の表の GPU Upload Heap のリングも、同じ組の区画を頭に戻す（Backlog 15）
        }
        // 完了したフェンスの値までの物を手放す（遅延解放。GPU がもう読んでいない物だけ）
        m_deferredReleases.Collect(completedValue);
        // 返す予約の枡も、GPU がもう読んでいない物だけ空き列に戻す
        m_gpuDescriptorHeap.CollectFreed(completedValue);
        // 同じ番号の組を最後に使ったフレームの GPU の時間を読む（GPU はその組の仕事を終えている。読み戻しの 3 段目。計算のリストの分（計算 N-3 は、直接 N-3 が
        // GPU 側で待ったので終えている）も後ろに足す）。読んだ後に、直接の区画を使い始める（計算の区画は OpenComputeCommandList が使い始める）
        m_completedGpuTimings.clear();
        m_timestampQueries.ReadResults(m_frameIndex, m_completedGpuTimings);
        m_computeTimestampQueries.ReadResults(m_frameIndex, m_completedGpuTimings);
        m_timestampQueries.NewFrame(m_frameIndex);
        m_computeFenceValueThisFrame = 0;
        for (CommandListSlot& slot : m_commandListSlots) {
            slot.m_isRecordedThisFrame = false;
        }
        // 主の束（番号 0）を開き、裏のバッファを的にして消す（ほかの束は RenderSystem が OpenCommandList で開く。7d の ③）
        if (!OpenCommandListSlot(0, true)) {
            return; // Error は出してある（フレームは開かない）
        }
        m_isFrameOpen = true;
        ID3D12GraphicsCommandList* const commandList = m_commandListSlots[0].m_list.Get();
        // フレーム全体の GPU の時間（EndFrame が最後の束で終える）と、消去の区切り（マーカーの区切りと同じ所。7d）
        m_frameGpuSection = BeginGpuTiming(commandList, kFrameTimingName);
        BeginMarker(commandList, L"BeginFrame");
        const std::optional<std::uint32_t> clearSection = BeginGpuTiming(commandList, kBeginFrameTimingName);
        // 前のフレームのパスがためたままの遷移は無い決まり（RenderSystem がパスの後にアサートで見る。残っていると、このフレームの頭に古い遷移が出る）
        ENGINE_ASSERT(!m_resourceStateTracker.HasPendingBarriers(), "Resource barriers are left pending from the last frame.");
        // 裏のバッファは、Present の後は PRESENT の状態。描く前に RENDER_TARGET に遷移させる（EndFrame が戻す）。遷移は BindBackBuffer が出す
        m_resourceStateTracker.Transition(m_backBuffers[m_frameIndex], D3D12_RESOURCE_STATE_RENDER_TARGET);
        BindBackBuffer(m_resourceStateTracker, commandList);
        commandList->ClearRenderTargetView(m_backBufferRtvs[m_frameIndex].m_cpu, clearColor.data(), 0, nullptr);
        commandList->ClearDepthStencilView(m_depthDsv.m_cpu, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 0, 0, nullptr);
        EndGpuTiming(commandList, clearSection);
        EndMarker(commandList);
    }

    bool GraphicsDevice::OpenCommandListSlot(std::uint32_t slot, bool isMainThreadList) {
        ENGINE_ASSERT(slot < kCommandListSlotCount, "slot is out of range.");
        CommandListSlot& commandListSlot = m_commandListSlots[slot];
        if (commandListSlot.m_isOpen || commandListSlot.m_isRecordedThisFrame) {
            ENGINE_LOG_ERROR(std::format("failed: the command list {} is opened twice in one frame.", slot));
            return false;
        }
        // この組のアロケーターは、同じ番号の組を最後に使ったフレームの GPU の仕事を BeginFrame が待ったので、もう Reset できる
        HRESULT result = commandListSlot.m_allocators[m_frameIndex]->Reset();
        if (FAILED(result)) {
            if (!CheckDeviceRemoved(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12CommandAllocator::Reset (command list {}, hr=0x{:08X}).", slot, ToLogValue(result)));
            }
            return false;
        }
        result = commandListSlot.m_list->Reset(commandListSlot.m_allocators[m_frameIndex].Get(), nullptr);
        if (FAILED(result)) {
            if (!CheckDeviceRemoved(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12GraphicsCommandList::Reset (command list {}, hr=0x{:08X}).", slot, ToLogValue(result)));
            }
            return false;
        }
        commandListSlot.m_isOpen = true;
        commandListSlot.m_isRecordedThisFrame = true;
        if (isMainThreadList) {
            m_mainCommandListSlot = slot;
        }
        // シェーダーから見えるヒープを、このコマンドリストに置く（同じ種類は 1 本だけ。リストごとに置く。置かずに描くと、デバッグレイヤーが Draw で止める。descriptor-heaps の guide）
        ID3D12DescriptorHeap* const descriptorHeaps[] = { m_gpuDescriptorHeap.GetHeap() };
        commandListSlot.m_list->SetDescriptorHeaps(1, descriptorHeaps);
        return true;
    }

    std::optional<GraphicsDevice::CommandListHandle> GraphicsDevice::OpenCommandList(std::uint32_t slot, bool isMainThreadList) {
        if (!m_isFrameOpen) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::OpenCommandList is called outside BeginFrame and EndFrame.");
            return std::nullopt;
        }
        if (slot == 0 || slot >= kCommandListSlotCount) {
            ENGINE_LOG_ERROR(std::format("failed: GraphicsDevice::OpenCommandList is called with an invalid slot ({}).", slot));
            return std::nullopt;
        }
        if (!OpenCommandListSlot(slot, isMainThreadList)) {
            return std::nullopt;
        }
        return GetCommandListHandle(slot);
    }

    void GraphicsDevice::CloseCommandList(std::uint32_t slot) {
        ENGINE_ASSERT(slot < kCommandListSlotCount, "slot is out of range.");
        CommandListSlot& commandListSlot = m_commandListSlots[slot];
        if (!commandListSlot.m_isOpen) {
            ENGINE_LOG_ERROR(std::format("failed: GraphicsDevice::CloseCommandList is called for the command list {} that is not open.", slot));
            return;
        }
        const HRESULT result = commandListSlot.m_list->Close();
        commandListSlot.m_isOpen = false;
        if (FAILED(result) && !CheckDeviceRemoved(result)) {
            // 閉じられないリストは出せない（記録に誤りがある。Debug ではデバッグレイヤーが文を出してある）。閉じられなかったリストは次の Reset も
            // E_INVALIDARG で失敗し続け、毎フレーム Error が出るだけなので、描くのを止める（EndFrame が出さず、Application が周回を抜ける）。
            // 出さなかったフレームのバリアは実行されないので、資源の状態の記録（ResourceStateTracker）も GPU とずれる。続けずに止めるのはそのため
            ENGINE_LOG_ERROR(std::format("failed: ID3D12GraphicsCommandList::Close (command list {}, hr=0x{:08X}). The frame has a recording error (see the debug layer message above). Rendering stops.", slot, ToLogValue(result)));
            m_hasFrameRecordingFailed = true;
        }
    }

    GraphicsDevice::CommandListHandle GraphicsDevice::GetCommandListHandle(std::uint32_t slot) const {
        ENGINE_ASSERT(slot < kCommandListSlotCount && m_commandListSlots[slot].m_isOpen, "GetCommandListHandle is called for a command list that is not open.");
        const CommandListSlot& commandListSlot = m_commandListSlots[slot];
        return CommandListHandle{ commandListSlot.m_list.Get(), commandListSlot.m_list4.Get(), commandListSlot.m_list6.Get() };
    }

    bool GraphicsDevice::IsCommandListOpen(std::uint32_t slot) const {
        ENGINE_ASSERT(slot < kCommandListSlotCount, "slot is out of range.");
        return m_commandListSlots[slot].m_isOpen;
    }

    ID3D12GraphicsCommandList* GraphicsDevice::GetCommandList() const {
        ENGINE_ASSERT(m_isFrameOpen && m_commandListSlots[m_mainCommandListSlot].m_isOpen, "GetCommandList is called outside BeginFrame and EndFrame, or the main thread's command list is not open.");
        return m_commandListSlots[m_mainCommandListSlot].m_list.Get();
    }

    bool GraphicsDevice::IsMultisampleSupported(DXGI_FORMAT format, std::uint32_t sampleCount) const {
        ENGINE_ASSERT(m_device != nullptr, "GraphicsDevice::IsMultisampleSupported is called before Initialize.");
        if (m_device == nullptr) {
            return false;
        }
        if (sampleCount == 1) {
            return true;
        }
        // 標準の並び（品質 0）が使えるかは、品質の段の数が 1 以上か（0 ならその数を扱えない。形式ごとに違い、8 は形式によっては無い）
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels{};
        levels.Format = format;
        levels.SampleCount = sampleCount;
        levels.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
        return SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &levels, sizeof(levels))) && levels.NumQualityLevels > 0;
    }

    void GraphicsDevice::BindBackBuffer(ResourceStateTracker& tracker, ID3D12GraphicsCommandList* commandList) {
        if (!m_isFrameOpen) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::BindBackBuffer is called outside BeginFrame and EndFrame.");
            return;
        }
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        // 描く先の的から戻るとき、裏のバッファは RENDER_TARGET のまま（読み戻しも RENDER_TARGET に戻す）。ためた遷移（的を読む状態へ、など）を出してから置く
        tracker.Transition(m_backBuffers[m_frameIndex], D3D12_RESOURCE_STATE_RENDER_TARGET);
        tracker.Flush(commandList);
        commandList->OMSetRenderTargets(1, &m_backBufferRtvs[m_frameIndex].m_cpu, FALSE, &m_depthDsv.m_cpu);
        const CD3DX12_VIEWPORT viewport(0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height));
        commandList->RSSetViewports(1, &viewport);
        // D3D12 ではシザーのテストがいつも有効で、置かなければ空の矩形なので何も描かれない（D3D11 では Viewport だけでよかった）
        const CD3DX12_RECT scissor(0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height));
        commandList->RSSetScissorRects(1, &scissor);
    }

    void GraphicsDevice::EndFrame(std::span<const std::uint32_t> slotOrder) {
        if (!m_isFrameOpen) {
            return; // BeginFrame が開かなかったフレーム（Error は出してある）
        }
        const bool isLastListOpen = !slotOrder.empty() && slotOrder.back() < kCommandListSlotCount && m_commandListSlots[slotOrder.back()].m_isOpen;
        ENGINE_ASSERT(isLastListOpen || m_isDeviceLost, "EndFrame needs the last command list of the order to be open.");
        if (isLastListOpen) {
            // 最後の束のリストに、裏のバッファの PRESENT への遷移（Present は PRESENT の状態の裏のバッファしか出せない）と、フレーム全体の GPU の時間の終わりと、
            // このフレームの区切りの読み戻しのバッファへの写し（読むのは同じ番号の組を次に使う BeginFrame。7d）を積んでから閉じる
            ID3D12GraphicsCommandList* const lastList = m_commandListSlots[slotOrder.back()].m_list.Get();
            m_resourceStateTracker.Transition(m_backBuffers[m_frameIndex], D3D12_RESOURCE_STATE_PRESENT);
            m_resourceStateTracker.Flush(lastList);
            EndGpuTiming(lastList, m_frameGpuSection);
            m_frameGpuSection.reset();
            m_timestampQueries.Resolve(lastList);
            CloseCommandList(slotOrder.back());
        }
        else if (!m_isDeviceLost) {
            // 最後の束を開けなかった（Reset の失敗。Error は出してある）。PRESENT への遷移を積めないので、このフレームは出せない。描くのを止める（Close の失敗と同じ扱い）
            ENGINE_LOG_ERROR("failed: the last command list of the frame is not open at EndFrame; the frame cannot be presented. Rendering stops.");
            m_hasFrameRecordingFailed = true;
        }
        m_isFrameOpen = false;
        // 開いたままの束（RenderSystem の誤り）は閉じるだけ
        for (std::uint32_t slot = 0; slot < kCommandListSlotCount; ++slot) {
            if (m_commandListSlots[slot].m_isOpen) {
                ENGINE_LOG_ERROR(std::format("failed: the command list {} is still open at EndFrame; it is closed and not executed.", slot));
                (void)m_commandListSlots[slot].m_list->Close();
                m_commandListSlots[slot].m_isOpen = false;
                m_hasFrameRecordingFailed = true;
            }
        }
        if (m_isDeviceLost || m_hasFrameRecordingFailed) {
            return; // 閉じられなかった束がある（Error は CloseCommandList が出してある）か、落ちた
        }
        // このフレームに開いた束を、順にまとめて出す（記録は並べて行っても、GPU はこの順に実行する）
        std::array<ID3D12CommandList*, kCommandListSlotCount> commandLists{};
        UINT listCount = 0;
        for (const std::uint32_t slot : slotOrder) {
            if (slot < kCommandListSlotCount && m_commandListSlots[slot].m_isRecordedThisFrame) {
                commandLists[listCount++] = m_commandListSlots[slot].m_list.Get();
            }
        }
        // このフレームに計算のキューへ出した仕事（スキンの位置、BLAS、TLAS）を、直接のキューが GPU 側で待ってから出す（CPU は待たない。FW12-GPU-009）
        if (m_computeFenceValueThisFrame != 0) {
            m_computeFence.WaitOnQueue(m_commandQueue.Get(), m_computeFenceValueThisFrame);
        }
        m_commandQueue->ExecuteCommandLists(listCount, commandLists.data());
        // VSync を切っていて、ティアリングを許す旗が使えるなら、画面の更新を待たずに出す（枠なしの窓。8d）
        const UINT presentFlags = !m_isVSyncEnabled && m_isTearingSupported ? DXGI_PRESENT_ALLOW_TEARING : 0u;
        // VSync のときは、書き換えの m_presentInterval 回に 1 回出す（間に合わない間に 2 にすると、画面に出る長さがそろう）。呼び出しの時間も測る
        LARGE_INTEGER presentStart{};
        LARGE_INTEGER presentEnd{};
        LARGE_INTEGER presentFrequency{};
        (void)::QueryPerformanceCounter(&presentStart);
        HRESULT result = m_swapChain->Present(m_isVSyncEnabled ? m_presentInterval : 0u, presentFlags);
        (void)::QueryPerformanceCounter(&presentEnd);
        (void)::QueryPerformanceFrequency(&presentFrequency);
        m_lastPresentCallMilliseconds = presentFrequency.QuadPart > 0
            ? static_cast<double>(presentEnd.QuadPart - presentStart.QuadPart) * 1000.0 / static_cast<double>(presentFrequency.QuadPart)
            : 0.0;
        if (CheckDeviceRemoved(result)) {
            return;
        }
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IDXGISwapChain::Present (hr=0x{:08X}).", ToLogValue(result)));
        }
        // このフレームの終わりの印。同じ番号の組を次に使う BeginFrame が、この値を待つ
        m_frameFenceValues[m_frameIndex] = m_fence.Signal(m_commandQueue.Get());
        if (m_isReadbackRecorded) {
            // 読み戻しの写す命令はこのフレームの中にあるので、TryReadBackBuffer はこの値を待つ
            m_readbackFenceValue = m_frameFenceValues[m_frameIndex];
        }
    }

    void GraphicsDevice::WaitForGpu() {
        if (!m_commandQueue || !m_fence.IsInitialized() || m_isDeviceLost) {
            return;
        }
        // 計算のキューの仕事（7d の ②）も全部待つ（直接のキューが待たないまま終えた仕事があっても、ここで追いつく）
        if (m_computeQueue && m_computeFence.IsInitialized()) {
            m_computeFence.Wait(m_computeFence.Signal(m_computeQueue.Get()));
        }
        m_fence.Wait(m_fence.Signal(m_commandQueue.Get()));
        // 待っている間に落ちると、フェンスは UINT64_MAX で終わる（BeginFrame と同じ印）。待った後に資源を手放す側（Finalize、RenderSystem::Finalize、
        // DebugImGuiSystem::Finalize）が IsDeviceLost を見て捨てる道を選べるように、ここで確かめる（見ないと、落ちたデバイスの資源を Release して #921 が出る）
        if (m_fence.GetCompletedValue() == UINT64_MAX || m_computeFence.GetCompletedValue() == UINT64_MAX) {
            (void)CheckDeviceRemovedReason();
        }
    }

    bool GraphicsDevice::PollDeviceLost() {
        if (m_isDeviceLost || !m_fence.IsInitialized()) {
            return m_isDeviceLost;
        }
        // 落ちたデバイスでは、フェンスの完了した値が UINT64_MAX になる（BeginFrame と同じ印。フェンスの値は 1 ずつ増えるので、ほかの意味では現れない）
        if (m_fence.GetCompletedValue() == UINT64_MAX) {
            (void)CheckDeviceRemovedReason();
        }
        return m_isDeviceLost;
    }

    bool GraphicsDevice::RequestBackBufferReadback() {
        if (!m_isFrameOpen) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::RequestBackBufferReadback is called outside BeginFrame and EndFrame.");
            return false;
        }
        static_assert(kBackBufferFormat == DXGI_FORMAT_R8G8B8A8_UNORM, "TryReadBackBuffer copies the back buffer into ImageData (RGBA8) as it is.");
        return RequestReadback(m_backBuffers[m_frameIndex]);
    }

    bool GraphicsDevice::RequestReadback(TrackedResource& source) {
        if (!m_isFrameOpen) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::RequestReadback is called outside BeginFrame and EndFrame.");
            return false;
        }
        if (m_isReadbackRecorded) {
            ENGINE_LOG_WARN("The image is not read back twice in one frame.");
            return false;
        }
        ID3D12Resource* const sourceResource = source.m_resource.Get();
        if (sourceResource == nullptr) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::RequestReadback is called with a resource that is not created.");
            return false;
        }
        const D3D12_RESOURCE_DESC sourceDesc = sourceResource->GetDesc();
        // TryReadBackBuffer は 1 画素 4 バイト（RGBA8）のまま ImageData に写すので、R8G8B8A8_UNORM の 2D テクスチャだけを受ける（裏のバッファと、Rgba8Unorm の RenderTarget）
        if (sourceDesc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || sourceDesc.Format != DXGI_FORMAT_R8G8B8A8_UNORM) {
            ENGINE_LOG_ERROR(std::format("failed: GraphicsDevice::RequestReadback reads only R8G8B8A8_UNORM 2D textures (dimension {}, format {}).", static_cast<int>(sourceDesc.Dimension),
                static_cast<int>(sourceDesc.Format)));
            return false;
        }
        if (sourceDesc.Width == 0 || sourceDesc.Height == 0) {
            ENGINE_LOG_WARN("The image is not read back because its size is 0.");
            return false;
        }
        // 読み戻しのバッファの中の並びは、デバイスが決める（行の間隔は D3D12_TEXTURE_DATA_PITCH_ALIGNMENT（256）の倍数。全体の大きさも一緒に返る。
        // D3D11 の staging のテクスチャと違い、D3D12 の読み戻し先はバッファなので、テクスチャの並びを自分で置く）
        UINT rowCount = 0;
        UINT64 rowBytes = 0;
        UINT64 totalBytes = 0;
        m_device->GetCopyableFootprints(&sourceDesc, 0, 1, 0, &m_readbackFootprint, &rowCount, &rowBytes, &totalBytes);
        // 読み戻しのヒープ（CPU が読める。GPU から見ると遅いので、写す先にだけ使う）のバッファ。呼ぶたびに作り、読んだ後に手放す
        const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_READBACK);
        const CD3DX12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(totalBytes);
        const HRESULT result = m_device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(m_readbackBuffer.ReleaseAndGetAddressOf()));
        TrackGpuMemory(m_readbackBuffer.Get(), GpuMemoryCategory::Readback); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            if (!CheckDeviceRemoved(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the readback buffer (hr=0x{:08X}).", ToLogValue(result)));
            }
            return false;
        }
        (void)m_readbackBuffer->SetName(L"ReadbackBuffer");
        m_readbackTotalBytes = totalBytes;
        // 写す間だけ COPY_SOURCE にして、元の状態へ戻す（裏のバッファは描いている間 RENDER_TARGET で、後のパスと EndFrame はその前提。写す命令はバリアの後）。
        // 積むのは主の今のリスト（全部の束を記録した後の束）
        const D3D12_RESOURCE_STATES originalState = source.m_state;
        ID3D12GraphicsCommandList* const commandList = GetCommandList();
        m_resourceStateTracker.Transition(source, D3D12_RESOURCE_STATE_COPY_SOURCE);
        m_resourceStateTracker.Flush(commandList);
        const CD3DX12_TEXTURE_COPY_LOCATION copyDestination(m_readbackBuffer.Get(), m_readbackFootprint);
        const CD3DX12_TEXTURE_COPY_LOCATION copySource(sourceResource, 0);
        commandList->CopyTextureRegion(&copyDestination, 0, 0, 0, &copySource, nullptr);
        m_resourceStateTracker.Transition(source, originalState);
        m_resourceStateTracker.Flush(commandList);
        m_isReadbackRecorded = true;
        m_readbackFenceValue = 0; // EndFrame が積む
        return true;
    }

    std::optional<ImageData> GraphicsDevice::TryReadBackBuffer() {
        if (m_isFrameOpen) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::TryReadBackBuffer is called between BeginFrame and EndFrame (the copy has not been executed yet).");
            return std::nullopt;
        }
        if (!m_isReadbackRecorded) {
            ENGINE_LOG_WARN("The image is not read back because RequestReadback was not called in the last frame.");
            return std::nullopt;
        }
        m_isReadbackRecorded = false;
        if (m_isDeviceLost) {
            (void)m_readbackBuffer.Detach(); // 落ちたデバイスの物は Release しない（AbandonResources と同じ）
            m_readbackFenceValue = 0;
            ENGINE_LOG_ERROR("The image is not read back because the graphics device is lost.");
            return std::nullopt;
        }
        if (m_readbackFenceValue == 0) {
            // EndFrame がコマンドリストを出せなかった（Error は出してある）
            m_readbackBuffer.Reset();
            ENGINE_LOG_WARN("The image is not read back because the frame with the copy was not submitted.");
            return std::nullopt;
        }
        // 写す命令を含むフレームの GPU の仕事が終わるまで待つ（D3D11 では Map の中でドライバーが待っていた所。待たずに Map すると、前の中身かゴミを読む）
        m_fence.Wait(m_readbackFenceValue);
        m_readbackFenceValue = 0;
        if (m_fence.GetCompletedValue() == UINT64_MAX && CheckDeviceRemovedReason()) {
            // 待っている間に落ちた（Error は HandleDeviceRemoved が出し、撮る頼みを捨てる Warn は Application::Run が出すので、ここでは出さない。Map の失敗の道と同じ）
            (void)m_readbackBuffer.Detach();
            return std::nullopt;
        }
        const CD3DX12_RANGE cpuReadRange(0, static_cast<SIZE_T>(m_readbackTotalBytes));
        void* mapped = nullptr;
        const HRESULT result = m_readbackBuffer->Map(0, &cpuReadRange, &mapped);
        if (FAILED(result)) {
            if (CheckDeviceRemoved(result)) {
                (void)m_readbackBuffer.Detach();
            }
            else {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Resource::Map for the readback buffer (hr=0x{:08X}).", ToLogValue(result)));
                m_readbackBuffer.Reset();
            }
            return std::nullopt;
        }
        ImageData image;
        image.m_width = m_readbackFootprint.Footprint.Width;
        image.m_height = m_readbackFootprint.Footprint.Height;
        const std::size_t rowBytes = static_cast<std::size_t>(image.m_width) * 4;
        image.m_pixels.resize(rowBytes * image.m_height);
        // 1 行は RowPitch バイトおき（256 の倍数なので、行の終わりに詰め物があることがある）。詰め物を除いて、行の間に隙間の無い形にする
        const auto* rows = static_cast<const std::uint8_t*>(mapped) + m_readbackFootprint.Offset;
        for (std::uint32_t y = 0; y < image.m_height; ++y) {
            std::memcpy(image.m_pixels.data() + rowBytes * y, rows + static_cast<std::size_t>(m_readbackFootprint.Footprint.RowPitch) * y, rowBytes);
        }
        // 読んだだけなので、書いた範囲は空にして Unmap する
        const CD3DX12_RANGE writtenRange(0, 0);
        m_readbackBuffer->Unmap(0, &writtenRange);
        m_readbackBuffer.Reset(); // GPU は待った後なので、遅延解放を通さずに手放してよい
        return image;
    }

    void GraphicsDevice::ReleaseLater(Microsoft::WRL::ComPtr<IUnknown> object) {
        // 遅延解放の列は主のスレッドだけが触る（並べて記録する束の中で資源を手放すことは無い決まり。FW12-GPU-010）
        ENGINE_ASSERT(std::this_thread::get_id() == m_mainThread, "GraphicsDevice::ReleaseLater is called from a thread other than the main thread.");
        if (!object) {
            return;
        }
        if (m_isDeviceLost || !m_fence.IsInitialized()) {
            (void)object.Detach(); // 落ちたデバイスの物は Release しない（AbandonResources と同じ）
            return;
        }
        // 今のフレームの命令が参照しているかもしれないので、次に積む値（このフレームの EndFrame の Signal）まで持つ
        // 待っている大きさを数える（見積もりに数えた資源だけ。VRAM の窓の「遅延解放の待ち」。Backlog 13）
        const std::uint64_t bytes = FindTrackedGpuMemoryBytes(object.Get());
        m_deferredReleases.Push(std::move(object), m_fence.GetLastSignaledValue() + 1, bytes);
    }

    VideoMemoryInfo GraphicsDevice::QueryVideoMemory() {
        VideoMemoryInfo info;
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
        HRESULT result = m_adapter ? m_adapter.As(&adapter) : E_NOINTERFACE;
        DXGI_QUERY_VIDEO_MEMORY_INFO local{};
        DXGI_QUERY_VIDEO_MEMORY_INFO nonLocal{};
        if (SUCCEEDED(result)) {
            result = adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local);
        }
        if (SUCCEEDED(result)) {
            result = adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocal);
        }
        if (FAILED(result)) {
            // 取れなくても動く（VRAM の窓は「OS の値なし・見積もりだけ」と出す）。起動のログの Warn を増やさないように、ファイルにだけ 1 回書く
            if (!m_hasLoggedVideoMemoryFailure) {
                m_hasLoggedVideoMemoryFailure = true;
                ENGINE_LOG_INFO_TO_FILE(std::format("The video memory info is not available (IDXGIAdapter3::QueryVideoMemoryInfo, hr=0x{:08X}). Only the engine estimate is shown.",
                    ToLogValue(result)));
            }
            return info;
        }
        info.m_isAvailable = true;
        info.m_local = VideoMemorySegmentInfo{ local.Budget, local.CurrentUsage, local.CurrentReservation };
        info.m_nonLocal = VideoMemorySegmentInfo{ nonLocal.Budget, nonLocal.CurrentUsage, nonLocal.CurrentReservation };
        return info;
    }

    DeferredReleaseStats GraphicsDevice::GetDeferredReleaseStats() const {
        return DeferredReleaseStats{ m_deferredReleases.GetCount(), m_deferredReleases.GetBytes(), m_deferredReleases.GetPeakCount(), m_deferredReleases.GetPeakBytes() };
    }

    void GraphicsDevice::ResetGpuMemoryPeaks() {
        GetGpuMemoryCounters()->ResetPeaks();
        m_deferredReleases.ResetPeaks();
    }

    void GraphicsDevice::FreeDescriptorLater(const GpuDescriptor& descriptor) {
        if (!descriptor.IsValid()) {
            return;
        }
        if (m_isDeviceLost || !m_fence.IsInitialized()) {
            return; // 落ちたデバイスの枡は戻さない（ヒープごと捨てる）
        }
        // 今のフレームの命令がこの枡を読んでいるかもしれないので、次に積む値（このフレームの EndFrame の Signal）まで持つ（ReleaseLater と同じ）
        m_gpuDescriptorHeap.FreeLater(descriptor, m_fence.GetLastSignaledValue() + 1);
    }

    ResourceUploader& GraphicsDevice::GetResourceUploader() {
        if (m_isFrameOpen) {
            // 読み込み時だけに使う物。フレームの中で使うと、End が GPU を待ってフレームが止まる（AssetManager::LoadModel が Begin / End でまとめるのも、読み込み時に 1 回だけ待つため）
            ENGINE_LOG_WARN("The resource uploader is used inside a frame (between BeginFrame and EndFrame). End waits for the GPU and the frame stalls.");
        }
        return m_resourceUploader;
    }

    void GraphicsDevice::BeginMarker(ID3D12GraphicsCommandList* commandList, const wchar_t* name) {
        if (!m_isFrameOpen) {
            return;
        }
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        // 名前はそのまま出す（書式の文字列にしない。色は 0 で、PIX が選ぶ）
        BeginGpuEvent(commandList, name);
    }

    void GraphicsDevice::EndMarker(ID3D12GraphicsCommandList* commandList) {
        if (!m_isFrameOpen) {
            return;
        }
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        commandList->EndEvent();
    }

    std::optional<std::uint32_t> GraphicsDevice::BeginGpuTiming(ID3D12GraphicsCommandList* commandList, const wchar_t* name) {
        if (!m_isFrameOpen || !m_timestampQueries.IsInitialized()) {
            return std::nullopt;
        }
        return m_timestampQueries.Begin(commandList, name);
    }

    void GraphicsDevice::EndGpuTiming(ID3D12GraphicsCommandList* commandList, std::optional<std::uint32_t> section) {
        if (!section || !m_isFrameOpen) {
            return;
        }
        m_timestampQueries.End(commandList, *section);
    }

    ID3D12GraphicsCommandList4* GraphicsDevice::OpenComputeCommandList() {
        if (!m_isFrameOpen) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::OpenComputeCommandList is called outside BeginFrame and EndFrame.");
            return nullptr;
        }
        if (m_isComputeCommandListOpen || m_computeFenceValueThisFrame != 0) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::OpenComputeCommandList is called twice in one frame.");
            return nullptr;
        }
        if (!m_computeCommandList4) {
            return nullptr; // RayQuery を使えない GPU（加速構造を作る口が無い。レイの影も AO も使わないので、ふつうはここに来ない）
        }
        // この組の計算のアロケーターは、計算 N-3 を直接 N-3 が待ち、直接 N-3 を BeginFrame が待ったので、もう Reset できる
        HRESULT result = m_computeAllocators[m_frameIndex]->Reset();
        if (FAILED(result)) {
            if (!CheckDeviceRemoved(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12CommandAllocator::Reset for compute (hr=0x{:08X}).", ToLogValue(result)));
            }
            return nullptr;
        }
        result = m_computeCommandList->Reset(m_computeAllocators[m_frameIndex].Get(), nullptr);
        if (FAILED(result)) {
            if (!CheckDeviceRemoved(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12GraphicsCommandList::Reset for compute (hr=0x{:08X}).", ToLogValue(result)));
            }
            return nullptr;
        }
        m_isComputeCommandListOpen = true;
        // シェーダーから見えるヒープは、リストごとに置く（直接のリストと同じ 1 本）
        ID3D12DescriptorHeap* const descriptorHeaps[] = { m_gpuDescriptorHeap.GetHeap() };
        m_computeCommandList->SetDescriptorHeaps(1, descriptorHeaps);
        BeginGpuEvent(m_computeCommandList.Get(), kComputeTimingName);
        m_computeTimestampQueries.NewFrame(m_frameIndex);
        m_computeGpuSection = m_computeTimestampQueries.Begin(m_computeCommandList.Get(), kComputeTimingName);
        return m_computeCommandList4.Get();
    }

    bool GraphicsDevice::SubmitCompute() {
        if (!m_isComputeCommandListOpen) {
            ENGINE_LOG_ERROR("failed: GraphicsDevice::SubmitCompute is called without OpenComputeCommandList.");
            return false;
        }
        if (m_computeGpuSection) {
            m_computeTimestampQueries.End(m_computeCommandList.Get(), *m_computeGpuSection);
            m_computeGpuSection.reset();
        }
        m_computeTimestampQueries.Resolve(m_computeCommandList.Get());
        m_computeCommandList->EndEvent();
        const HRESULT result = m_computeCommandList->Close();
        m_isComputeCommandListOpen = false;
        if (FAILED(result)) {
            if (!CheckDeviceRemoved(result)) {
                // 直接のリストの Close の失敗と同じ扱い（記録に誤りがある。閉じられなかったリストは次の Reset も失敗し続ける）
                ENGINE_LOG_ERROR(std::format("failed: ID3D12GraphicsCommandList::Close for compute (hr=0x{:08X}). The compute work has a recording error. Rendering stops.", ToLogValue(result)));
                m_hasFrameRecordingFailed = true;
            }
            return false;
        }
        ID3D12CommandList* commandLists[] = { m_computeCommandList.Get() };
        m_computeQueue->ExecuteCommandLists(1, commandLists);
        // 計算の仕事の終わりの印。EndFrame が、直接のキューにこの値を GPU 側で待たせてから直接のリストを出す
        m_computeFenceValueThisFrame = m_computeFence.Signal(m_computeQueue.Get());
        return true;
    }

    bool GraphicsDevice::CreateDeviceAndQueue() {
        UINT factoryFlags = 0;
#if ENGINE_DEBUG_TOOLS
        if (m_isDebugLayerEnabled) {
            factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
        }
#endif
        HRESULT result = ::CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(m_factory.GetAddressOf()));
#if ENGINE_DEBUG_TOOLS
        if (FAILED(result) && factoryFlags != 0) {
            ENGINE_LOG_WARN(std::format("DXGI debug is not available (CreateDXGIFactory2 hr=0x{:08X}). Retrying without it.", ToLogValue(result)));
            result = ::CreateDXGIFactory2(0, IID_PPV_ARGS(m_factory.GetAddressOf()));
        }
#endif
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: CreateDXGIFactory2 (hr=0x{:08X}).", ToLogValue(result)));
            return false;
        }

        // アダプター: 高性能の方（ノート PC では、内蔵でない GPU）から順に見て、ソフトウェアでなく、最低の機能レベルでデバイスを作れて、
        // FW12 の要件（SM 6.6 と資源の結び付けの段 3）を満たす最初の物（D3D11 では nullptr で既定のアダプターに任せていた。D3D12 では自分で選ぶ）
        DXGI_ADAPTER_DESC1 adapterDesc{};
        for (UINT index = 0;; ++index) {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
            result = m_factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(adapter.GetAddressOf()));
            if (result == DXGI_ERROR_NOT_FOUND) {
                break;
            }
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: IDXGIFactory6::EnumAdapterByGpuPreference (hr=0x{:08X}).", ToLogValue(result)));
                return false;
            }
            DXGI_ADAPTER_DESC1 candidate{};
            if (FAILED(adapter->GetDesc1(&candidate)) || (candidate.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) {
                continue;
            }
            // 要件は、デバイスを作ってから問い合わせる（満たさないアダプターのデバイスは、ここで手放す）
            Microsoft::WRL::ComPtr<ID3D12Device> device;
            result = ::D3D12CreateDevice(adapter.Get(), kMinimumFeatureLevel, IID_PPV_ARGS(device.GetAddressOf()));
            if (FAILED(result)) {
                continue;
            }
            const std::string missing = DescribeMissingDeviceRequirement(device.Get());
            if (!missing.empty()) {
                ENGINE_LOG_WARN(std::format("Adapter {} is skipped: {}.", WideToUtf8(candidate.Description), missing));
                continue;
            }
            m_adapter = adapter;
            m_device = device;
            adapterDesc = candidate;
            break;
        }
        if (!m_adapter) {
            ENGINE_LOG_ERROR("failed: no hardware adapter supports Direct3D 12 with shader model 6.6 and resource binding tier 3.");
            return false;
        }
        (void)m_device->SetName(L"Device");
        m_adapterName = WideToUtf8(adapterDesc.Description);
        // 起動のときの機器の情報（9e4b。ログのファイルにも書く）: 名前、ベンダーとデバイスの番号、専用と共有のメモリ、ドライバーの版（UMD の版。CheckInterfaceSupport）。
        // 「Adapter: <名前> (」の形は、LT12 の台本が名前を読むので変えない
        LARGE_INTEGER driverVersion{};
        std::string driverText = "unknown";
        if (SUCCEEDED(m_adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &driverVersion))) {
            const auto high = static_cast<DWORD>(driverVersion.HighPart);
            const auto low = static_cast<DWORD>(driverVersion.LowPart);
            driverText = std::format("{}.{}.{}.{}", HIWORD(high), LOWORD(high), HIWORD(low), LOWORD(low));
        }
        m_adapterVendorId = adapterDesc.VendorId;
        m_adapterDeviceId = adapterDesc.DeviceId;
        m_adapterDriverVersion = driverText;
        ENGINE_LOG_INFO_TO_FILE(std::format("Adapter: {} (vendor 0x{:04X}, device 0x{:04X}, dedicated video memory {} MiB, shared {} MiB, driver {}).", m_adapterName,
            adapterDesc.VendorId, adapterDesc.DeviceId, adapterDesc.DedicatedVideoMemory / (1024 * 1024), adapterDesc.SharedSystemMemory / (1024 * 1024), driverText));
        ENGINE_LOG_INFO_TO_FILE(DescribeDeviceCapabilities(m_device.Get()));
        if (const std::string otherAdapters = DescribeOtherAdapters(m_factory.Get(), adapterDesc.AdapterLuid); !otherAdapters.empty()) {
            ENGINE_LOG_INFO_TO_FILE(otherAdapters);
        }
        // DXR の段（7c）。1.1 以上なら RayQuery を使える（無い GPU では、影はシャドウマップのまま。起動の要件にはしない）
        D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5{};
        if (SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options5, sizeof(options5))) && options5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1) {
            (void)m_device.As(&m_raytracingDevice);
        }
        ENGINE_LOG_INFO_TO_FILE(std::format("Raytracing tier: {} (RayQuery is {}).", ToRaytracingTierName(options5.RaytracingTier), m_raytracingDevice ? "supported" : "not supported"));
        // メッシュシェーダーの段（7b）。1 以上なら使える（無い GPU では、輪郭線は頂点シェーダーのまま。起動の要件にはしない）
        D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7{};
        m_isMeshShaderSupported = SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))) && options7.MeshShaderTier >= D3D12_MESH_SHADER_TIER_1;
        ENGINE_LOG_INFO_TO_FILE(std::format("Mesh shader tier: {} (mesh shaders are {}).", ToMeshShaderTierName(options7.MeshShaderTier), m_isMeshShaderSupported ? "supported" : "not supported"));
        // ビデオメモリを共有する GPU（内蔵の GPU）か（DOD-2 の ⑦ の H6。遮蔽のカリングの既定を決める）
        D3D12_FEATURE_DATA_ARCHITECTURE architecture{};
        m_isUnifiedMemoryArchitecture = SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE, &architecture, sizeof(architecture))) && architecture.UMA;
        ENGINE_LOG_INFO_TO_FILE(std::format("Memory architecture: {}.", m_isUnifiedMemoryArchitecture ? "unified (integrated GPU)" : "dedicated video memory"));
#if ENGINE_DEBUG_TOOLS
        if (m_isDebugLayerEnabled) {
            RegisterDebugLayerMessageCallback();
        }
#endif

        D3D12_COMMAND_QUEUE_DESC queueSetup{};
        queueSetup.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        queueSetup.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        queueSetup.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        queueSetup.NodeMask = 0;
        result = m_device->CreateCommandQueue(&queueSetup, IID_PPV_ARGS(m_commandQueue.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandQueue (hr=0x{:08X}).", ToLogValue(result)));
            return false;
        }
        (void)m_commandQueue->SetName(L"DirectCommandQueue");
        // 計算のキュー（7d の ②）。スキンの計算と加速構造の作成を直接のキューと別に出し、直接のキューが GPU 側で待つ。どの D3D12 のデバイスにもある（機能の段は要らない）
        queueSetup.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
        result = m_device->CreateCommandQueue(&queueSetup, IID_PPV_ARGS(m_computeQueue.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandQueue for compute (hr=0x{:08X}).", ToLogValue(result)));
            return false;
        }
        (void)m_computeQueue->SetName(L"ComputeCommandQueue");
        // 写しのキュー（7d の ④）。読み込みの写し（ResourceUploader）を直接のキューと別に出し、直接のキューが GPU 側で待つ。どのデバイスにもある
        queueSetup.Type = D3D12_COMMAND_LIST_TYPE_COPY;
        result = m_device->CreateCommandQueue(&queueSetup, IID_PPV_ARGS(m_copyQueue.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandQueue for copy (hr=0x{:08X}).", ToLogValue(result)));
            return false;
        }
        (void)m_copyQueue->SetName(L"CopyCommandQueue");
        return true;
    }

    bool GraphicsDevice::CreateFrameResources() {
        // 記録の束ごとに、組ごとのアロケーターとコマンドリスト 1 本（7d の ③）。リストは 1 本を全部のフレームで使い回す。作った直後は開いているので、
        // Reset と対になるように閉じておく
        HRESULT result = S_OK;
        for (std::uint32_t slot = 0; slot < kCommandListSlotCount; ++slot) {
            CommandListSlot& commandListSlot = m_commandListSlots[slot];
            for (std::uint32_t index = 0; index < kFrameCount; ++index) {
                result = m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(commandListSlot.m_allocators[index].GetAddressOf()));
                if (FAILED(result)) {
                    ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandAllocator (command list {}, frame {}, hr=0x{:08X}).", slot, index, ToLogValue(result)));
                    return false;
                }
                (void)commandListSlot.m_allocators[index]->SetName(std::format(L"CommandAllocator{}_{}", slot, index).c_str());
            }
            result = m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, commandListSlot.m_allocators[0].Get(), nullptr, IID_PPV_ARGS(commandListSlot.m_list.GetAddressOf()));
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandList (command list {}, hr=0x{:08X}).", slot, ToLogValue(result)));
                return false;
            }
            (void)commandListSlot.m_list->SetName(std::format(L"CommandList{}", slot).c_str()); // DRED の記録に出る名前（0 前、1 影、2 場面、3 後）
            if (m_raytracingDevice) {
                (void)commandListSlot.m_list.As(&commandListSlot.m_list4); // 加速構造を作る口（同じコマンドリスト）
            }
            // メッシュシェーダーを流す口（同じコマンドリスト）。段が 1 以上でも口が取れなければ（古い実行時）、使えない物として扱う
            if (m_isMeshShaderSupported && FAILED(commandListSlot.m_list.As(&commandListSlot.m_list6))) {
                ENGINE_LOG_WARN("ID3D12GraphicsCommandList6 is not available; mesh shaders are treated as not supported.");
                m_isMeshShaderSupported = false;
            }
            result = commandListSlot.m_list->Close();
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12GraphicsCommandList::Close after creation (command list {}, hr=0x{:08X}).", slot, ToLogValue(result)));
                return false;
            }
        }
        // 計算のキューの組ごとのアロケーターとリスト 1 本（7d の ②。直接の物と同じ形。作った直後は開いているので閉じておく）
        for (std::uint32_t index = 0; index < kFrameCount; ++index) {
            result = m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE, IID_PPV_ARGS(m_computeAllocators[index].GetAddressOf()));
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandAllocator for compute (frame {}, hr=0x{:08X}).", index, ToLogValue(result)));
                return false;
            }
            (void)m_computeAllocators[index]->SetName(std::format(L"ComputeCommandAllocator{}", index).c_str());
        }
        result = m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COMPUTE, m_computeAllocators[0].Get(), nullptr, IID_PPV_ARGS(m_computeCommandList.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandList for compute (hr=0x{:08X}).", ToLogValue(result)));
            return false;
        }
        (void)m_computeCommandList->SetName(L"ComputeCommandList");
        if (m_raytracingDevice) {
            (void)m_computeCommandList.As(&m_computeCommandList4); // 加速構造を作る口（計算のリストでも作れる）
        }
        result = m_computeCommandList->Close();
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12GraphicsCommandList::Close after creation for compute (hr=0x{:08X}).", ToLogValue(result)));
            return false;
        }
        if (!m_fence.Initialize(m_device.Get()) || !m_computeFence.Initialize(m_device.Get())) {
            return false;
        }
        m_frameFenceValues.fill(0);
        if (!m_uploadRing.Initialize(m_device.Get(), kUploadRingBytesPerFrame, kFrameCount, L"UploadRing")) {
            return false;
        }
        if (!m_resourceUploader.Initialize(m_device.Get(), m_commandQueue.Get(), m_copyQueue.Get(), m_fence)) {
            return false;
        }
        // GPU の時間（タイムスタンプ。7d）。作れなくても起動は続ける（測る道具なので。BeginGpuTiming は記録しない）。計算のリストの分は別のキューなので別に持つ
        if (!m_timestampQueries.Initialize(m_device.Get(), m_commandQueue.Get(), kFrameCount, L"GpuTimestampQueries")) {
            ENGINE_LOG_WARN("The timestamp queries could not be created; GPU timings are not measured.");
        }
        if (!m_computeTimestampQueries.Initialize(m_device.Get(), m_computeQueue.Get(), kFrameCount, L"ComputeTimestampQueries")) {
            ENGINE_LOG_WARN("The compute timestamp queries could not be created; the compute queue's GPU timings are not measured.");
        }
        return true;
    }

    void GraphicsDevice::CreateObjectTableRing() {
        // 対応の問い合わせ（D3D12_FEATURE_D3D12_OPTIONS16。Resizable BAR が要る。古い OS では問い合わせ自体が失敗し、非対応とみなす）
        D3D12_FEATURE_DATA_D3D12_OPTIONS16 options16{};
        m_isGpuUploadHeapSupported =
            SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS16, &options16, sizeof(options16))) && options16.GPUUploadHeapSupported != FALSE;
        bool isCreated = false;
        if (m_isGpuUploadHeapRequested && m_isGpuUploadHeapSupported) {
            // 物の表だけを置く 2 本目のリング（区画は kObjectTableRingBytesPerFrame × kFrameCount）と、その生の SRV
            isCreated = m_objectTableRing.Initialize(m_device.Get(), kObjectTableRingBytesPerFrame, kFrameCount, L"ObjectTableRing", D3D12_HEAP_TYPE_GPU_UPLOAD);
            if (isCreated) {
                const std::optional<GpuDescriptor> descriptor = m_gpuDescriptorHeap.TryAllocate();
                if (descriptor) {
                    WriteByteAddressBufferSrv(m_device.Get(), m_objectTableRing.GetResource(), kObjectTableRingBytesPerFrame * kFrameCount, *descriptor);
                    m_objectTableRingSrv = *descriptor;
                } else {
                    m_objectTableRing.Finalize(); // まだ GPU は使っていないので、すぐ手放してよい
                    isCreated = false;
                }
            }
            if (!isCreated) {
                ENGINE_LOG_WARN("The GPU upload heap ring for the object table could not be created. The object table stays in the upload ring.");
            }
        }
        m_gpuUploadHeapState = ChooseGpuUploadHeapState(m_isGpuUploadHeapRequested, m_isGpuUploadHeapSupported, isCreated);
        ENGINE_LOG_INFO_TO_FILE(std::format("GPU upload heap: {} (object table: {}).", m_isGpuUploadHeapSupported ? "supported" : "not supported",
            GetGpuUploadHeapStateName(m_gpuUploadHeapState)));
    }

    bool GraphicsDevice::CreateUploadRingView() {
        // リングのバッファ全体の生の SRV（アップロードのヒープのバッファも SRV で読める。スキンのメッシュシェーダーが、リングに写した頂点モーフの差分を読む。7b）。
        // シェーダーから見えるヒープを作った後に借りる（Finalize で、GPU を待った後に返す）
        ENGINE_ASSERT(m_uploadRing.IsInitialized() && m_gpuDescriptorHeap.IsInitialized(), "the upload ring and the shader-visible heap must be created first.");
        const std::optional<GpuDescriptor> descriptor = m_gpuDescriptorHeap.TryAllocate();
        if (!descriptor) {
            return false; // Error は GpuDescriptorHeap が出す
        }
        WriteByteAddressBufferSrv(m_device.Get(), m_uploadRing.GetResource(), kUploadRingBytesPerFrame * kFrameCount, *descriptor);
        m_uploadRingSrv = *descriptor;
        return true;
    }

    UINT GraphicsDevice::GetSwapChainFlags() const {
        UINT flags = m_isTearingSupported ? static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) : 0u;
        // 待てるスワップチェーン（Backlog 14）。作る時と ResizeBuffers で同じ旗にする（違うと DXGI の誤り）
        if (m_isFrameLatencyWaitableRequested) {
            flags |= static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT);
        }
        return flags;
    }

    bool GraphicsDevice::SetupFrameLatencyWaitableObject() {
        if (!m_isFrameLatencyWaitableRequested) {
            return true;
        }
        Microsoft::WRL::ComPtr<IDXGISwapChain2> swapChain2;
        HRESULT result = m_swapChain.As(&swapChain2);
        if (SUCCEEDED(result)) {
            result = swapChain2->SetMaximumFrameLatency(m_maxFrameLatency);
        }
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IDXGISwapChain2::SetMaximumFrameLatency ({}, hr=0x{:08X}).", m_maxFrameLatency, ToLogValue(result)));
            return false;
        }
        m_frameLatencyWaitableObject = swapChain2->GetFrameLatencyWaitableObject();
        if (m_frameLatencyWaitableObject == nullptr) {
            ENGINE_LOG_ERROR("failed: IDXGISwapChain2::GetFrameLatencyWaitableObject returned null.");
            return false;
        }
        ENGINE_LOG_INFO_TO_FILE(std::format("Frame latency waitable swap chain: on (max frame latency {}).", m_maxFrameLatency));
        return true;
    }

    void GraphicsDevice::CloseFrameLatencyWaitableObject() {
        if (m_frameLatencyWaitableObject != nullptr) {
            (void)::CloseHandle(m_frameLatencyWaitableObject);
            m_frameLatencyWaitableObject = nullptr;
        }
    }

    bool GraphicsDevice::SetMaxFrameLatency(std::uint32_t maxFrameLatency) {
        if (m_frameLatencyWaitableObject == nullptr) {
            return false;
        }
        const std::uint32_t clamped = std::clamp<std::uint32_t>(maxFrameLatency, 1u, kFrameCount);
        Microsoft::WRL::ComPtr<IDXGISwapChain2> swapChain2;
        HRESULT result = m_swapChain.As(&swapChain2);
        if (SUCCEEDED(result)) {
            result = swapChain2->SetMaximumFrameLatency(clamped);
        }
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IDXGISwapChain2::SetMaximumFrameLatency ({}, hr=0x{:08X}).", clamped, ToLogValue(result)));
            return false;
        }
        m_maxFrameLatency = clamped;
        return true;
    }

    bool GraphicsDevice::TryGetPresentStatistics(std::uint32_t& lastPresentCount, std::uint32_t& displayedPresentCount, std::int64_t& syncQpc) const {
        lastPresentCount = 0;
        displayedPresentCount = 0;
        syncQpc = 0;
        if (!m_swapChain || m_isDeviceLost) {
            return false;
        }
        UINT count = 0;
        if (FAILED(m_swapChain->GetLastPresentCount(&count))) {
            return false;
        }
        lastPresentCount = count;
        // 窓のときは取れないことがある（DXGI_ERROR_FRAME_STATISTICS_DISJOINT など）。そのときは 0 のまま（測りはフェンスの代わりを使う）
        DXGI_FRAME_STATISTICS statistics{};
        if (SUCCEEDED(m_swapChain->GetFrameStatistics(&statistics))) {
            displayedPresentCount = statistics.PresentCount;
            syncQpc = statistics.SyncQPCTime.QuadPart;
        }
        return true;
    }

    bool GraphicsDevice::CreateSwapChain(HWND window) {
        // ティアリングを許す旗が使えるか（8d。使えない PC では旗を付けない。作る時・ResizeBuffers・Present の 3 か所を、この 1 つの欄で決める）
        BOOL isTearingAllowed = FALSE;
        m_isTearingSupported =
            SUCCEEDED(m_factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &isTearingAllowed, sizeof(isTearingAllowed))) && isTearingAllowed != FALSE;
        ENGINE_LOG_INFO_TO_FILE(std::format("Tearing with VSync off: {}.", m_isTearingSupported ? "supported" : "not supported"));
        // 裏のバッファは kFrameCount 枚の FLIP_DISCARD（Present の後の中身は決まっていない）。窓のクライアント領域の大きさで作り、アルファは使わない
        const DXGI_SWAP_CHAIN_DESC1 chainDesc{
            .Width = static_cast<UINT>(m_width),
            .Height = static_cast<UINT>(m_height),
            .Format = kBackBufferFormat,
            .Stereo = FALSE,
            .SampleDesc = { .Count = 1, .Quality = 0 },
            .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
            .BufferCount = kFrameCount,
            .Scaling = DXGI_SCALING_STRETCH,
            .SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
            .AlphaMode = DXGI_ALPHA_MODE_IGNORE,
            .Flags = GetSwapChainFlags(),
        };
        // D3D12 では、スワップチェーンをデバイスでなくキューに結び付ける（Present はキューの命令として出る）
        Microsoft::WRL::ComPtr<IDXGISwapChain1> createdChain;
        HRESULT result = m_factory->CreateSwapChainForHwnd(m_commandQueue.Get(), window, &chainDesc, nullptr, nullptr, createdChain.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IDXGIFactory2::CreateSwapChainForHwnd (hr=0x{:08X}).", ToLogValue(result)));
            return false;
        }
        // 裏のバッファの番号（GetCurrentBackBufferIndex）は IDXGISwapChain3 の口なので、先にその口で持ち直す
        result = createdChain.As(&m_swapChain);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IDXGISwapChain1::QueryInterface for IDXGISwapChain3 (hr=0x{:08X}).", ToLogValue(result)));
            return false;
        }
        // Alt+Enter を DXGI に扱わせない（スワップチェーンを作った後に、同じファクトリーで窓に印を付ける）。DXGI は既定で Alt+Enter を受けて排他の全画面
        // （SetFullscreenState）に切り替えるが、画面を持たない高性能のアダプター（2 つの GPU のノート PC）では、その中の GetContainingOutput が
        // DXGI ERROR #80 で失敗する。全画面が要るときは、Window 側で枠なしの最大化として作る
        result = m_factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
        if (FAILED(result)) {
            ENGINE_LOG_WARN(std::format("failed: IDXGIFactory::MakeWindowAssociation (hr=0x{:08X}). Alt+Enter is left to DXGI.", ToLogValue(result)));
        }
        return true;
    }

    bool GraphicsDevice::CreateBackBufferResources() {
        for (std::uint32_t index = 0; index < kFrameCount; ++index) {
            const HRESULT result = m_swapChain->GetBuffer(index, IID_PPV_ARGS(m_backBuffers[index].m_resource.GetAddressOf()));
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: IDXGISwapChain::GetBuffer (buffer {}, hr=0x{:08X}).", index, ToLogValue(result)));
                return false;
            }
            // 作った直後（ResizeBuffers の後も）の裏のバッファは PRESENT（= COMMON）の状態
            m_backBuffers[index].m_state = D3D12_RESOURCE_STATE_PRESENT;
            TrackGpuMemory(m_backBuffers[index].m_resource.Get(), GpuMemoryCategory::BackBuffer); // 見積もりに数える（ResizeBuffers で手放されると引かれる。Backlog 13）
            (void)m_backBuffers[index].m_resource->SetName(std::format(L"BackBuffer{}", index).c_str());
            if (!m_backBufferRtvs[index].IsValid()) {
                const std::optional<DescriptorHandle> handle = m_rtvAllocator.TryAllocate();
                if (!handle) {
                    return false;
                }
                m_backBufferRtvs[index] = *handle;
            }
            m_device->CreateRenderTargetView(m_backBuffers[index].m_resource.Get(), nullptr, m_backBufferRtvs[index].m_cpu);
        }

        // 深度バッファ（既定のヒープ。最初から DEPTH_WRITE の状態で作る。消す値を資源に覚えさせておくと、同じ値で消すときに速く、デバッグレイヤーの警告も出ない）
        const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_DEFAULT);
        const CD3DX12_RESOURCE_DESC depthDesc = CD3DX12_RESOURCE_DESC::Tex2D(kDepthFormat, static_cast<UINT64>(m_width), static_cast<UINT>(m_height), 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        const CD3DX12_CLEAR_VALUE clearValue(kDepthFormat, 1.0f, 0);
        const HRESULT result = m_device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &depthDesc, D3D12_RESOURCE_STATE_DEPTH_WRITE, &clearValue, IID_PPV_ARGS(m_depthBuffer.GetAddressOf()));
        TrackGpuMemory(m_depthBuffer.Get(), GpuMemoryCategory::BackBuffer); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the depth buffer (hr=0x{:08X}).", ToLogValue(result)));
            return false;
        }
        (void)m_depthBuffer->SetName(L"DepthBuffer");
        if (!m_depthDsv.IsValid()) {
            const std::optional<DescriptorHandle> handle = m_dsvAllocator.TryAllocate();
            if (!handle) {
                return false;
            }
            m_depthDsv = *handle;
        }
        m_device->CreateDepthStencilView(m_depthBuffer.Get(), nullptr, m_depthDsv.m_cpu);
        return true;
    }

    void GraphicsDevice::DestroyBackBufferResources() {
        m_depthBuffer.Reset();
        for (TrackedResource& backBuffer : m_backBuffers) {
            backBuffer = TrackedResource{};
        }
    }

    void GraphicsDevice::AbandonResources() {
#if ENGINE_DEBUG_TOOLS
        UnregisterDebugLayerMessageCallback();
#endif
        for (TrackedResource& backBuffer : m_backBuffers) {
            (void)backBuffer.m_resource.Detach();
            backBuffer.m_state = D3D12_RESOURCE_STATE_COMMON;
        }
        (void)m_depthBuffer.Detach();
        (void)m_readbackBuffer.Detach();
        m_isReadbackRecorded = false;
        m_readbackFenceValue = 0;
        m_timestampQueries.Abandon();
        m_computeTimestampQueries.Abandon();
        m_completedGpuTimings.clear();
        m_frameGpuSection.reset();
        m_computeGpuSection.reset();
        m_computeFenceValueThisFrame = 0;
        m_isComputeCommandListOpen = false;
        m_backBufferRtvs.fill(DescriptorHandle{});
        m_depthDsv = DescriptorHandle{};
        m_dsvAllocator.Abandon();
        m_rtvAllocator.Abandon();
        m_uploadRingSrv = GpuDescriptor{};
        m_objectTableRingSrv = GpuDescriptor{};
        m_gpuDescriptorHeap.Abandon();
        m_deferredReleases.Abandon();
        m_resourceUploader.Abandon();
        m_uploadRing.Abandon();
        m_objectTableRing.Abandon();
        m_gpuUploadHeapState = GpuUploadHeapState::Off;
        m_isGpuUploadHeapSupported = false;
        m_fence.Abandon();
        m_computeFence.Abandon();
        m_frameFenceValues.fill(0);
        m_isMeshShaderSupported = false;
        m_isUnifiedMemoryArchitecture = false;
        m_isTearingSupported = false;
        for (CommandListSlot& slot : m_commandListSlots) {
            (void)slot.m_list6.Detach();
            (void)slot.m_list4.Detach();
            (void)slot.m_list.Detach();
            for (Microsoft::WRL::ComPtr<ID3D12CommandAllocator>& allocator : slot.m_allocators) {
                (void)allocator.Detach();
            }
            slot.m_isOpen = false;
            slot.m_isRecordedThisFrame = false;
        }
        m_mainCommandListSlot = 0;
        (void)m_computeCommandList4.Detach();
        (void)m_computeCommandList.Detach();
        for (Microsoft::WRL::ComPtr<ID3D12CommandAllocator>& allocator : m_computeAllocators) {
            (void)allocator.Detach();
        }
        CloseFrameLatencyWaitableObject(); // 合図の HANDLE は OS の物なので、落ちたデバイスでも閉じてよい
        (void)m_swapChain.Detach();
        (void)m_commandQueue.Detach();
        (void)m_computeQueue.Detach();
        (void)m_copyQueue.Detach();
        (void)m_raytracingDevice.Detach();
        (void)m_device.Detach();
        (void)m_adapter.Detach();
        (void)m_factory.Detach();
        m_frameIndex = 0;
        m_width = 0;
        m_height = 0;
        m_isDeviceLost = false; // 捨て終えた（2 回目の Finalize は、何も無い状態として通る）
        m_hasFrameRecordingFailed = false;
    }

    void GraphicsDevice::HandleDeviceRemoved(HRESULT result) {
        if (m_isDeviceLost) {
            return; // 記録は 1 回だけ
        }
        const HRESULT reason = m_device->GetDeviceRemovedReason();
        ENGINE_LOG_ERROR(std::format("The graphics device is removed (hr=0x{:08X}, reason=0x{:08X}). Rendering stops.", ToLogValue(result), ToLogValue(reason)));
        m_isDeviceLost = true;
#if ENGINE_DEBUG_TOOLS
        LogDeviceRemovedExtendedData();
#endif
    }

    bool GraphicsDevice::CheckDeviceRemoved(HRESULT result) {
        if (result != DXGI_ERROR_DEVICE_REMOVED && result != DXGI_ERROR_DEVICE_RESET) {
            return false;
        }
        HandleDeviceRemoved(result);
        return true;
    }

    bool GraphicsDevice::CheckDeviceRemovedReason() {
        // GetDeviceRemovedReason は、落ちていなければ S_OK、落ちていればその理由（DXGI_ERROR_DEVICE_HUNG など）を返す
        const HRESULT reason = m_device->GetDeviceRemovedReason();
        if (SUCCEEDED(reason)) {
            return false;
        }
        HandleDeviceRemoved(reason);
        return true;
    }

#if ENGINE_DEBUG_TOOLS
    void GraphicsDevice::EnableDebugLayer(bool isGpuBasedValidationEnabled) {
        Microsoft::WRL::ComPtr<ID3D12Debug> debug;
        HRESULT result = ::D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf()));
        if (FAILED(result)) {
            // Graphics Tools（デバッグレイヤー）が入っていない環境では、デバッグなしで続ける（D3D11 の DXGI_ERROR_SDK_COMPONENT_MISSING と同じ扱い）
            ENGINE_LOG_WARN(std::format("D3D12 debug layer is not available (D3D12GetDebugInterface hr=0x{:08X}). Continuing without it.", ToLogValue(result)));
            return;
        }
        debug->EnableDebugLayer();
        m_isDebugLayerEnabled = true;
        if (!isGpuBasedValidationEnabled) {
            ENGINE_LOG_INFO("D3D12 debug layer is enabled (GPU-based validation is off).");
            return;
        }
        Microsoft::WRL::ComPtr<ID3D12Debug1> debug1;
        result = debug.As(&debug1);
        if (FAILED(result)) {
            ENGINE_LOG_WARN(std::format("GPU-based validation is not available (ID3D12Debug1 hr=0x{:08X}).", ToLogValue(result)));
            return;
        }
        // GPU ベースの検証: バリアの漏れ、資源の状態の誤り、ディスクリプタの誤りを、GPU 側でシェーダーに検証を差し込んで見つける（重い）
        debug1->SetEnableGPUBasedValidation(TRUE);
        // キューをまたぐ同期の検証（既定で on。GPU 検証と一緒に明示する）
        debug1->SetEnableSynchronizedCommandQueueValidation(TRUE);
        ENGINE_LOG_INFO("D3D12 debug layer and GPU-based validation are enabled.");
    }

    void GraphicsDevice::RegisterDebugLayerMessageCallback() {
        Microsoft::WRL::ComPtr<ID3D12InfoQueue1> infoQueue;
        HRESULT result = m_device.As(&infoQueue);
        if (FAILED(result)) {
            ENGINE_LOG_WARN(std::format("Debug layer messages are shown only in the debugger output (ID3D12InfoQueue1 hr=0x{:08X}).", ToLogValue(result)));
            return;
        }
        result = infoQueue->RegisterMessageCallback(&GraphicsDevice::OnDebugLayerMessage, D3D12_MESSAGE_CALLBACK_FLAG_NONE, nullptr, &m_messageCallbackCookie);
        if (FAILED(result)) {
            ENGINE_LOG_WARN(std::format("Debug layer messages are shown only in the debugger output (ID3D12InfoQueue1::RegisterMessageCallback hr=0x{:08X}).", ToLogValue(result)));
            m_messageCallbackCookie = 0;
            return;
        }
        // デバッガーが付いているときは、ERROR と CORRUPTION の文の所で止める（付いていないときは、ログに出すだけ）
        if (::IsDebuggerPresent()) {
            (void)infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, TRUE);
            (void)infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, TRUE);
        }
    }

    void GraphicsDevice::EnableDeviceRemovedExtendedData() {
        Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedDataSettings1> settings;
        const HRESULT result = ::D3D12GetDebugInterface(IID_PPV_ARGS(settings.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_WARN(std::format("DRED is not available (D3D12GetDebugInterface hr=0x{:08X}).", ToLogValue(result)));
            return;
        }
        // 自動のパンくず: コマンドリストごとに、GPU がどの命令まで終えたかを記録する。ページフォールト: 落ちた番地と、その近くの資源の名前。
        // 文脈: パンくずに、マーカー（BeginMarker が積む PIX の旧来の印。GpuMarkerBlob.h）の名前を付ける。どれも GPU の仕事を少し重くするので Debug だけ
        settings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
        settings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
        settings->SetBreadcrumbContextEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    }

    void GraphicsDevice::LogDeviceRemovedExtendedData() {
        Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedData1> dred;
        HRESULT result = m_device.As(&dred);
        if (FAILED(result)) {
            ENGINE_LOG_WARN(std::format("DRED data is not available (ID3D12DeviceRemovedExtendedData1 hr=0x{:08X}).", ToLogValue(result)));
            return;
        }
        D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 breadcrumbs{};
        result = dred->GetAutoBreadcrumbsOutput1(&breadcrumbs);
        if (FAILED(result)) {
            ENGINE_LOG_WARN(std::format("DRED: no auto-breadcrumbs (hr=0x{:08X}).", ToLogValue(result)));
        }
        for (const D3D12_AUTO_BREADCRUMB_NODE1* node = SUCCEEDED(result) ? breadcrumbs.pHeadAutoBreadcrumbNode : nullptr; node != nullptr; node = node->pNext) {
            const UINT completed = node->pLastBreadcrumbValue != nullptr ? *node->pLastBreadcrumbValue : 0;
            ENGINE_LOG_ERROR(std::format("DRED: command list '{}' on queue '{}': {} of {} operations completed.", ToUtf8OrEmpty(node->pCommandListDebugNameW), ToUtf8OrEmpty(node->pCommandQueueDebugNameW), completed, node->BreadcrumbCount));
            // 最後に終わった命令の前後を出す（終わっていない最初の命令が、落ちた所の候補。マーカーの名前は文脈として付く）
            const UINT begin = completed > kDredContextOperations ? completed - kDredContextOperations : 0;
            const UINT end = std::min(node->BreadcrumbCount, completed + kDredContextOperations);
            for (UINT index = begin; index < end; ++index) {
                std::string context;
                for (UINT contextIndex = 0; contextIndex < node->BreadcrumbContextsCount; ++contextIndex) {
                    if (node->pBreadcrumbContexts[contextIndex].BreadcrumbIndex == index) {
                        context = " '" + ToUtf8OrEmpty(node->pBreadcrumbContexts[contextIndex].pContextString) + "'";
                        break;
                    }
                }
                const char* state = index < completed ? " (completed)" : (index == completed ? " <- not completed" : "");
                ENGINE_LOG_ERROR(std::format("DRED:   [{}] {}{}{}", index, GetBreadcrumbOperationName(node->pCommandHistory[index]), context, state));
            }
        }
        D3D12_DRED_PAGE_FAULT_OUTPUT1 pageFault{};
        result = dred->GetPageFaultAllocationOutput1(&pageFault);
        if (FAILED(result)) {
            ENGINE_LOG_WARN(std::format("DRED: no page fault data (hr=0x{:08X}).", ToLogValue(result)));
            return;
        }
        ENGINE_LOG_ERROR(std::format("DRED: page fault VA=0x{:016X}.", static_cast<unsigned long long>(pageFault.PageFaultVA)));
        for (const D3D12_DRED_ALLOCATION_NODE1* node = pageFault.pHeadExistingAllocationNode; node != nullptr; node = node->pNext) {
            ENGINE_LOG_ERROR(std::format("DRED:   existing allocation '{}' (type {}).", ToUtf8OrEmpty(node->ObjectNameW), static_cast<int>(node->AllocationType)));
        }
        for (const D3D12_DRED_ALLOCATION_NODE1* node = pageFault.pHeadRecentFreedAllocationNode; node != nullptr; node = node->pNext) {
            ENGINE_LOG_ERROR(std::format("DRED:   recently freed allocation '{}' (type {}).", ToUtf8OrEmpty(node->ObjectNameW), static_cast<int>(node->AllocationType)));
        }
    }

    void GraphicsDevice::ReportLiveDeviceObjects() {
        if (!m_device || !m_isDebugLayerEnabled) {
            return;
        }
        Microsoft::WRL::ComPtr<ID3D12DebugDevice> debugDevice;
        if (FAILED(m_device.As(&debugDevice))) {
            return;
        }
        // 手放し忘れがあれば、SetName の名前で出る（デバイス自身の 1 行は、この口がデバイスを参照するので必ず残る）
        (void)debugDevice->ReportLiveDeviceObjects(D3D12_RLDO_DETAIL | D3D12_RLDO_IGNORE_INTERNAL);
    }

    void GraphicsDevice::UnregisterDebugLayerMessageCallback() {
        if (m_messageCallbackCookie == 0 || !m_device) {
            return;
        }
        Microsoft::WRL::ComPtr<ID3D12InfoQueue1> infoQueue;
        if (SUCCEEDED(m_device.As(&infoQueue))) {
            (void)infoQueue->UnregisterMessageCallback(m_messageCallbackCookie);
        }
        m_messageCallbackCookie = 0;
    }

    void __stdcall GraphicsDevice::OnDebugLayerMessage(D3D12_MESSAGE_CATEGORY category, D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id, LPCSTR description, [[maybe_unused]] void* context) {
        // 文の頭に D3D12 と重さと ID を付けて、デバッグレイヤーの文だと分かるようにする（発生元の関数名は、この関数になる）
        switch (severity) {
        case D3D12_MESSAGE_SEVERITY_CORRUPTION:
            ENGINE_LOG_ERROR(std::format("D3D12 CORRUPTION #{} (category {}): {}", static_cast<int>(id), static_cast<int>(category), description != nullptr ? description : ""));
            break;
        case D3D12_MESSAGE_SEVERITY_ERROR:
            ENGINE_LOG_ERROR(std::format("D3D12 ERROR #{} (category {}): {}", static_cast<int>(id), static_cast<int>(category), description != nullptr ? description : ""));
            break;
        case D3D12_MESSAGE_SEVERITY_WARNING:
            ENGINE_LOG_WARN(std::format("D3D12 WARNING #{} (category {}): {}", static_cast<int>(id), static_cast<int>(category), description != nullptr ? description : ""));
            break;
        default:
            break; // INFO と MESSAGE は出さない（多い。デバッガーの出力の窓には出る）
        }
    }
#endif
} // namespace Engine
