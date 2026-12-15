#include "Engine/Render/HiZPass.h"

#include <format>
#include <optional>
#include <span>
#include <string>

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/OcclusionCulling.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/SceneTargetPass.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Render/DebugTargetView.h"
#endif

namespace Engine {
    namespace {
        /// @brief 山の形式（深度の値をそのまま持つ）。
        constexpr DXGI_FORMAT kPyramidFormat = DXGI_FORMAT_R32_FLOAT;
        /// @brief 1 つの群のスレッドの数（一辺。HiZBuild.hlsli の HIZ_BUILD_GROUP_SIZE と同じ）。
        constexpr std::uint32_t kBuildGroupSize = 8;
        /// @brief 資源の番号（b12）の並び（HiZBuild.hlsli の HIZ_BUILD_*_SLOT と同じ）。
        constexpr std::uint32_t kSourceSlot = 0;
        constexpr std::uint32_t kTargetSlot = 1;
        constexpr std::uint32_t kBuildIndexCount = 2;
        static_assert(kBuildIndexCount <= kComputeIndexCount, "the Hi-Z build shaders use more resource indices than the compute root signature has.");

        /// @brief 山を作る計算シェーダーの定数（b11。HiZBuild.hlsli の cbuffer HiZBuildBuffer と同じ並び）。
        struct HiZBuildCB final {
            std::uint32_t g_hiZSourceSize[2] = {};
            std::uint32_t g_hiZTargetSize[2] = {};
            std::uint32_t g_hiZSampleCount = 1;
            std::uint32_t g_hiZPadding[3] = {};
        };
        static_assert(sizeof(HiZBuildCB) == 32, "HiZBuildCB must match cbuffer HiZBuildBuffer in HiZBuild.hlsli.");

        [[nodiscard]] std::uint32_t DivideRoundUp(std::uint32_t value, std::uint32_t divisor) { return (value + divisor - 1) / divisor; }
    } // namespace

    HiZPass::~HiZPass() { Finalize(); }

    bool HiZPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        m_device = &device;
        m_renderSystem = &renderSystem;
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_buildDepthShader = renderSystem.LoadEngineComputeShader("HiZBuildDepthCS");
        m_buildDepthMsaaShader = renderSystem.LoadEngineComputeShader("HiZBuildDepthMsaaCS");
        m_downsampleShader = renderSystem.LoadEngineComputeShader("HiZDownsampleCS");
        if (m_buildDepthShader == nullptr || m_buildDepthMsaaShader == nullptr || m_downsampleShader == nullptr) {
            Finalize();
            return false; // Error は LoadEngineComputeShader が出す
        }
#if ENGINE_DEBUG_TOOLS
        // 途中の的の窓に、山の段を深度として出す（段が無いフレームと、その段の無い大きさでは出さない）
        for (std::size_t i = 0; i < kDebugMips.size(); ++i) {
            renderSystem.RegisterDebugTarget({ std::format("HiZ mip {}", kDebugMips[i]), DebugTargetViewMode::Depth, [this, i] {
                                                  ViewPyramid& view = m_views[static_cast<std::size_t>(RenderViewId::Main)];
                                                  if (view.m_latest < 0) {
                                                      return DebugTargetSource{};
                                                  }
                                                  Pyramid& v = view.m_pyramids[static_cast<std::size_t>(view.m_latest)];
                                                  if (v.m_pyramid.m_resource == nullptr || !v.m_debugSrvs[i].IsValid()) {
                                                      return DebugTargetSource{};
                                                  }
                                                  return DebugTargetSource{ &v.m_pyramid, v.m_debugSrvs[i].m_index, ComputeHiZMipSize(v.m_baseWidth, kDebugMips[i]),
                                                      ComputeHiZMipSize(v.m_baseHeight, kDebugMips[i]) };
                                              } });
        }
#endif
        return true;
    }

    void HiZPass::Finalize() {
        if (m_device != nullptr) {
            for (ViewPyramid& view : m_views) {
                for (Pyramid& pyramid : view.m_pyramids) {
                    ReleasePyramid(pyramid);
                }
                view.m_latest = -1;
                view.m_isFrameValid = false;
            }
        }
        m_buildDepthShader.reset();
        m_buildDepthMsaaShader.reset();
        m_downsampleShader.reset();
        m_pipelineStates = nullptr;
        m_renderSystem = nullptr;
        m_device = nullptr;
    }

    const HiZFrame* HiZPass::FindFrame(const RenderContext& context) const {
        return context.m_viewFrame.m_id == RenderViewId::Main ? FindViewFrame(context) : nullptr;
    }

    const HiZFrame* HiZPass::FindViewFrame(const RenderContext& context) const {
        const auto index = static_cast<std::size_t>(context.m_viewFrame.m_id);
        if (index >= m_views.size() || !m_views[index].m_isFrameValid || m_views[index].m_latest < 0) {
            return nullptr;
        }
        return &m_views[index].m_pyramids[static_cast<std::size_t>(m_views[index].m_latest)].m_frame;
    }

    const HiZFrame* HiZPass::FindLatestFrame(const RenderContext& context) const {
        const auto index = static_cast<std::size_t>(context.m_viewFrame.m_id);
        if (index >= m_views.size() || m_views[index].m_latest < 0) {
            return nullptr;
        }
        const Pyramid& pyramid = m_views[index].m_pyramids[static_cast<std::size_t>(m_views[index].m_latest)];
        return pyramid.m_pyramid.m_resource != nullptr ? &pyramid.m_frame : nullptr;
    }

    const TrackedResource& HiZPass::GetPyramid() const {
        const ViewPyramid& view = m_views[static_cast<std::size_t>(RenderViewId::Main)];
        return view.m_pyramids[static_cast<std::size_t>(view.m_latest < 0 ? 0 : view.m_latest)].m_pyramid;
    }

    void HiZPass::Draw(RenderContext& context) {
        const auto viewIndex = static_cast<std::size_t>(context.m_viewFrame.m_id);
        if (viewIndex >= m_views.size()) {
            return;
        }
        ViewPyramid& viewPyramid = m_views[viewIndex];
        viewPyramid.m_isFrameValid = false;
        // 最後に作った方でない 1 枚に作る（最後に作った山は、MS の道の遮蔽の 2 段目が前のフレームの山として読む。DOD-2 の ⑪）
        const int target = viewPyramid.m_latest == 0 ? 1 : 0;
        Pyramid& v = viewPyramid.m_pyramids[static_cast<std::size_t>(target)];
        ENGINE_ASSERT(m_renderSystem != nullptr, "HiZPass is not initialized.");
        // 試す物が無いフレームと、遮蔽の試しを切ってあるフレームは作らない（GPU の時間を使わない）。試す物は、メインの視点の草木と、その視点の遮蔽の候補
        const bool hasVegetation = context.m_viewFrame.m_id == RenderViewId::Main && !context.m_frame.m_queue.GetVegetationItems().empty();
        const bool hasCandidates = m_occlusion != nullptr && m_occlusion->HasCandidates(context);
        if (!m_renderSystem->IsOcclusionCullingEnabled() || (!hasVegetation && !hasCandidates)) {
            return;
        }
        RenderTarget* const sceneTarget = m_sceneTargetPass->FindActiveTarget(context);
        if (sceneTarget == nullptr) {
            return; // 場面の的に描かないフレーム
        }
        const RenderTargetDesc& targetDesc = sceneTarget->GetDesc();
        const std::uint32_t baseWidth = ComputeHiZBaseSize(targetDesc.m_width);
        const std::uint32_t baseHeight = ComputeHiZBaseSize(targetDesc.m_height);
        const std::uint32_t mipCount = ComputeHiZMipCount(baseWidth, baseHeight);
        const RenderView& view = context.GetView();
        const std::optional<HiZTestParams> params = TryMakeHiZTestParams(view.m_view, view.m_projection, targetDesc.m_width, targetDesc.m_height, mipCount);
        if (!params) {
            return; // 透視でない射影（平行投影など）は試さない
        }
        if ((baseWidth != v.m_baseWidth || baseHeight != v.m_baseHeight || mipCount != v.m_mipCount || v.m_pyramid.m_resource == nullptr) &&
            !CreatePyramid(v, baseWidth, baseHeight, mipCount)) {
            return; // Error は CreatePyramid が出す
        }
        const bool isMultisampled = targetDesc.m_sampleCount > 1;
        ComputeShader& depthShader = isMultisampled ? *m_buildDepthMsaaShader : *m_buildDepthShader;
        ID3D12PipelineState* const depthPipeline = m_pipelineStates->FindOrCreateCompute(depthShader);
        ID3D12PipelineState* const downsamplePipeline = m_pipelineStates->FindOrCreateCompute(*m_downsampleShader);
        if (depthPipeline == nullptr || downsamplePipeline == nullptr) {
            return; // Error は PipelineStateCache が出す
        }

        ResourceStateTracker& tracker = context.m_stateTracker;
        // 1. 段 0: 場面の深度（計算で読む状態）から作る（遷移は DispatchCompute が出す）
        tracker.Transition(sceneTarget->GetDepth(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        tracker.Transition(v.m_pyramid, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        bool isBuilt = context.BindComputePipeline(depthPipeline);
        if (isBuilt) {
            HiZBuildCB constants;
            constants.g_hiZSourceSize[0] = targetDesc.m_width;
            constants.g_hiZSourceSize[1] = targetDesc.m_height;
            constants.g_hiZTargetSize[0] = baseWidth;
            constants.g_hiZTargetSize[1] = baseHeight;
            constants.g_hiZSampleCount = targetDesc.m_sampleCount;
            isBuilt = context.SetComputeConstants(std::as_bytes(std::span<const HiZBuildCB>(&constants, 1)));
            if (isBuilt) {
                const std::array<std::uint32_t, kBuildIndexCount> indices{ sceneTarget->GetDepthSrvIndex(), v.m_mipUavs[0].m_index };
                context.SetComputeIndices(indices);
                context.DispatchCompute(DivideRoundUp(baseWidth, kBuildGroupSize), DivideRoundUp(baseHeight, kBuildGroupSize));
            }
        }
        // 2. 段 1 から: 前の段の 2 × 2 の最大（段の間は UAV のバリア）
        if (isBuilt && mipCount > 1) {
            isBuilt = context.BindComputePipeline(downsamplePipeline);
            for (std::uint32_t mip = 1; isBuilt && mip < mipCount; ++mip) {
                tracker.UnorderedAccessBarrier(v.m_pyramid);
                HiZBuildCB constants;
                constants.g_hiZSourceSize[0] = ComputeHiZMipSize(baseWidth, mip - 1);
                constants.g_hiZSourceSize[1] = ComputeHiZMipSize(baseHeight, mip - 1);
                constants.g_hiZTargetSize[0] = ComputeHiZMipSize(baseWidth, mip);
                constants.g_hiZTargetSize[1] = ComputeHiZMipSize(baseHeight, mip);
                isBuilt = context.SetComputeConstants(std::as_bytes(std::span<const HiZBuildCB>(&constants, 1)));
                if (isBuilt) {
                    const std::array<std::uint32_t, kBuildIndexCount> indices{ v.m_mipUavs[mip - 1].m_index, v.m_mipUavs[mip].m_index };
                    context.SetComputeIndices(indices);
                    context.DispatchCompute(DivideRoundUp(constants.g_hiZTargetSize[0], kBuildGroupSize), DivideRoundUp(constants.g_hiZTargetSize[1], kBuildGroupSize));
                }
            }
        }
        // 3. 山を読む状態へ移し、場面の的を描く先に置き直す（深度を DEPTH_WRITE へ戻す。草木はこのまま描く）
        tracker.Transition(v.m_pyramid, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        context.BindTarget(*sceneTarget);
        if (!isBuilt) {
            return; // リングが溢れたか、計算の PSO を置けなかった（このフレームは試さない）
        }
        v.m_frame.m_params = *params;
        v.m_frame.m_srvIndex = v.m_pyramidSrv.m_index;
        v.m_frame.m_pyramid = &v.m_pyramid;
        viewPyramid.m_latest = target;
        viewPyramid.m_isFrameValid = true;
    }

    bool HiZPass::CreatePyramid(Pyramid& view, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount) {
        ENGINE_ASSERT(m_device != nullptr, "HiZPass::CreatePyramid is called before Initialize.");
        ReleasePyramid(view);
        ID3D12Device* const device = m_device->GetDevice();
        const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
        const CD3DX12_RESOURCE_DESC desc =
            CD3DX12_RESOURCE_DESC::Tex2D(kPyramidFormat, width, height, 1, static_cast<UINT16>(mipCount), 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        const HRESULT result =
            device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(view.m_pyramid.m_resource.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the Hi-Z pyramid ({} x {}, {} mips, hr=0x{:08X}).", width, height, mipCount,
                static_cast<unsigned int>(result)));
            return false;
        }
        view.m_pyramid.m_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        (void)view.m_pyramid.m_resource->SetName(L"HiZPyramid");
        GpuDescriptorHeap& heapAllocator = m_device->GetGpuDescriptorHeap();
        const auto allocate = [&heapAllocator](GpuDescriptor& out) {
            const std::optional<GpuDescriptor> descriptor = heapAllocator.TryAllocate();
            if (!descriptor) {
                return false; // Error は GpuDescriptorHeap が出す
            }
            out = *descriptor;
            return true;
        };
        if (!allocate(view.m_pyramidSrv)) {
            ReleasePyramid(view);
            return false;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = kPyramidFormat;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MostDetailedMip = 0;
        srvDesc.Texture2D.MipLevels = mipCount;
        device->CreateShaderResourceView(view.m_pyramid.m_resource.Get(), &srvDesc, view.m_pyramidSrv.m_cpu);
        for (std::uint32_t mip = 0; mip < mipCount; ++mip) {
            if (!allocate(view.m_mipUavs[mip])) {
                ReleasePyramid(view);
                return false;
            }
            D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
            uavDesc.Format = kPyramidFormat;
            uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            uavDesc.Texture2D.MipSlice = mip;
            device->CreateUnorderedAccessView(view.m_pyramid.m_resource.Get(), nullptr, &uavDesc, view.m_mipUavs[mip].m_cpu);
        }
#if ENGINE_DEBUG_TOOLS
        for (std::size_t i = 0; i < kDebugMips.size(); ++i) {
            if (kDebugMips[i] >= mipCount) {
                continue;
            }
            if (!allocate(view.m_debugSrvs[i])) {
                ReleasePyramid(view);
                return false;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC mipSrvDesc = srvDesc;
            mipSrvDesc.Texture2D.MostDetailedMip = kDebugMips[i];
            mipSrvDesc.Texture2D.MipLevels = 1;
            device->CreateShaderResourceView(view.m_pyramid.m_resource.Get(), &mipSrvDesc, view.m_debugSrvs[i].m_cpu);
        }
#endif
        view.m_baseWidth = width;
        view.m_baseHeight = height;
        view.m_mipCount = mipCount;
        return true;
    }

    void HiZPass::ReleasePyramid(Pyramid& view) {
        ENGINE_ASSERT(m_device != nullptr, "HiZPass::ReleasePyramid is called before Initialize.");
        const auto free = [this](GpuDescriptor& descriptor) {
            if (descriptor.IsValid()) {
                m_device->FreeDescriptorLater(descriptor);
            }
            descriptor = GpuDescriptor{};
        };
        free(view.m_pyramidSrv);
        for (GpuDescriptor& uav : view.m_mipUavs) {
            free(uav);
        }
        for (GpuDescriptor& srv : view.m_debugSrvs) {
            free(srv);
        }
        if (view.m_pyramid.m_resource != nullptr) {
            m_device->ReleaseLater(std::move(view.m_pyramid.m_resource));
        }
        view.m_pyramid = TrackedResource{};
        view.m_baseWidth = 0;
        view.m_baseHeight = 0;
        view.m_mipCount = 0;
        view.m_frame = HiZFrame{};
    }
} // namespace Engine
