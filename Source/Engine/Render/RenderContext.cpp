#include "Engine/Render/RenderContext.h"

#include <array>
#include <cstring>
#include <format>

#include <d3d12.h>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    void RenderContext::BindTarget(RenderTarget& target) {
        ENGINE_ASSERT(target.IsCreated(), "RenderContext::BindTarget is called with a render target that is not created.");
        if (!target.IsCreated()) {
            return;
        }
        if (target.GetColor().m_resource != nullptr) {
            m_stateTracker.Transition(target.GetColor(), D3D12_RESOURCE_STATE_RENDER_TARGET);
        }
        if (target.GetDepth().m_resource != nullptr) {
            m_stateTracker.Transition(target.GetDepth(), D3D12_RESOURCE_STATE_DEPTH_WRITE);
        }
        // 描く先の遷移と、パスがためた読む側の遷移を、1 回の ResourceBarrier で出してから置く（Clear と Draw はバリアの後）
        m_stateTracker.Flush(m_commandList);
        target.Bind(m_commandList);
        m_target = &target;
    }

    void RenderContext::BindTargetColorOnly(RenderTarget& target) {
        ENGINE_ASSERT(target.IsCreated() && target.GetColor().m_resource != nullptr, "RenderContext::BindTargetColorOnly is called with a render target that has no color.");
        if (!target.IsCreated() || target.GetColor().m_resource == nullptr) {
            return;
        }
        m_stateTracker.Transition(target.GetColor(), D3D12_RESOURCE_STATE_RENDER_TARGET);
        m_stateTracker.Flush(m_commandList);
        target.BindColorOnly(m_commandList);
        m_target = &target;
    }

    void RenderContext::BindBackBuffer() {
        m_target = nullptr;
        m_isSwapChainBufferBound = false;
        if (m_outputTarget != nullptr) {
            // 出力は最後の的（Debug。8c-1）。前の束の終わり（影の束と場面の束を記録する前）で RenderSystem が描く状態にしてあるので、ここでは遷移を積まない（読むだけ。並べて記録する影の束と場面の束が、
            // 同じ資源の状態を書かないため。FW12-GPU-010）。パスがためた遷移（影の絵を読む状態へ、など）は出してから置く
            ENGINE_ASSERT(m_outputTarget->GetColor().m_state == D3D12_RESOURCE_STATE_RENDER_TARGET && m_outputTarget->GetDepth().m_state == D3D12_RESOURCE_STATE_DEPTH_WRITE,
                "The final target is not writable. RenderSystem::Draw must transition it at the end of the pre batch (before the shadow and scene batches).");
            m_stateTracker.Flush(m_commandList);
            m_outputTarget->Bind(m_commandList);
            return;
        }
        // GraphicsDevice::BindBackBuffer が、裏のバッファの遷移（ふつうは RENDER_TARGET のまま）と、この束のためたバリアを出してから置く
        m_device.BindBackBuffer(m_stateTracker, m_commandList);
    }

    std::uint64_t RenderContext::GetUsableRingBytes(std::uint32_t alignment) const {
        const std::uint64_t remainingBytes = m_device.GetUploadRing().GetRemainingBytes(alignment);
        return remainingBytes > m_reservedRingBytes ? remainingBytes - m_reservedRingBytes : 0;
    }

    bool RenderContext::BindObject(std::uint32_t objectIndex) const {
        if (!m_objectTable) {
            return false;
        }
        std::array<std::uint32_t, kObjectConstantCount> constants{};
        constants[kObjectTableIndexConstant] = m_objectTable->m_srvIndex;
        constants[kObjectTableOffsetConstant] = m_objectTable->m_offset;
        constants[kObjectIndexConstant] = objectIndex;
        m_commandList->SetGraphicsRoot32BitConstants(kRootParameterObjectConstants, kObjectConstantCount, constants.data(), 0);
        return true;
    }

    void RenderContext::BindSwapChainBuffer() {
        m_device.BindBackBuffer(m_stateTracker, m_commandList);
        m_target = nullptr;
        m_isSwapChainBufferBound = true;
    }

    DXGI_FORMAT RenderContext::GetTargetColorFormat() const {
        if (m_target != nullptr) {
            return m_target->GetColorFormat();
        }
        return m_outputTarget != nullptr && !m_isSwapChainBufferBound ? m_outputTarget->GetColorFormat() : GraphicsDevice::kBackBufferFormat;
    }

    DXGI_FORMAT RenderContext::GetTargetDepthFormat() const {
        if (m_target != nullptr) {
            return m_target->GetDepthFormat();
        }
        return m_outputTarget != nullptr && !m_isSwapChainBufferBound ? m_outputTarget->GetDepthFormat() : GraphicsDevice::kDepthFormat;
    }

    std::uint32_t RenderContext::GetTargetSampleCount() const {
        if (m_target != nullptr) {
            return m_target->GetSampleCount();
        }
        // 裏のバッファはいつも 1 サンプル（フリップモデルのスワップチェーンは多重サンプルにできない）。最後の的と編集用の的も 1 サンプルで作る（8c-2）
        return m_outputTarget != nullptr && !m_isSwapChainBufferBound ? m_outputTarget->GetSampleCount() : 1u;
    }

    const RenderView& RenderContext::GetView() const {
        ENGINE_ASSERT(m_viewFrame.m_view != nullptr, "RenderViewFrame::m_view is not set (RenderSystem::Draw sets it for every view it draws).");
        return *m_viewFrame.m_view;
    }

    bool RenderContext::BindComputePipeline(ID3D12PipelineState* pipelineState) {
        ENGINE_ASSERT(m_computeRootSignature != nullptr, "RenderContext::m_computeRootSignature is not set (RenderSystem sets it at the head of every batch).");
        if (m_computeRootSignature == nullptr || pipelineState == nullptr) {
            return false; // PSO を作れなかった Error は PipelineStateCache が出す
        }
        // 計算のルートシグネチャは描画の物と別の欄（SetComputeRoot*）。リストの頭と、別のルートシグネチャ（AO、スキンの位置）の後は、計算のルートの引数が
        // 全部置いていない状態になる（同じ物を置き直したときは、前の引数が残る）。どちらか分からないので、b0 はここで毎回置く
        m_commandList->SetComputeRootSignature(m_computeRootSignature);
        if (m_frameConstantsGpuAddress != 0) {
            m_commandList->SetComputeRootConstantBufferView(kComputeRootParameterFrameCB, m_frameConstantsGpuAddress);
        }
        m_commandList->SetPipelineState(pipelineState);
        return true;
    }

    bool RenderContext::SetComputeConstants(std::span<const std::byte> constants) {
        if (constants.size() > kMaxComputeConstantsBytes) {
            ENGINE_LOG_ERROR(std::format("failed: the compute constants must be {} bytes at most ({} bytes).", kMaxComputeConstantsBytes, constants.size()));
            return false;
        }
        // 定数バッファの番地は 256 の境界（kDefaultAlignment）。ルート CBV は大きさを持たず、CS は自分の cbuffer の大きさまで読むので、渡した分の後ろを
        // 256 の境界まで 0 で埋める（埋めないと、リングの同じ区画を前に使ったフレームの残りを読む）。空でも 0 を 256 バイト置く（置かないと、b11 は
        // 前の計算の値か、リストの頭なら置いていない番地のまま）
        const std::size_t alignment = UploadRing::kDefaultAlignment;
        const std::size_t paddedSize = constants.empty() ? alignment : (constants.size() + alignment - 1) / alignment * alignment;
        const std::optional<UploadAllocation> allocation = m_device.GetUploadRing().TryAllocate(paddedSize, UploadRing::kDefaultAlignment);
        if (!allocation) {
            return false; // 溢れの Error は UploadRing が出す
        }
        if (!constants.empty()) {
            std::memcpy(allocation->m_cpu, constants.data(), constants.size());
        }
        std::memset(static_cast<std::byte*>(allocation->m_cpu) + constants.size(), 0, paddedSize - constants.size());
        m_commandList->SetComputeRootConstantBufferView(kComputeRootParameterConstants, allocation->m_gpu);
        return true;
    }

    void RenderContext::SetComputeIndices(std::span<const std::uint32_t> indices, std::uint32_t firstIndex) {
        ENGINE_ASSERT(firstIndex <= kComputeIndexCount && indices.size() <= kComputeIndexCount - firstIndex, "RenderContext::SetComputeIndices is called with more indices than kComputeIndexCount.");
        if (firstIndex > kComputeIndexCount || indices.size() > kComputeIndexCount - firstIndex || indices.empty()) {
            return;
        }
        m_commandList->SetComputeRoot32BitConstants(kComputeRootParameterIndices, static_cast<UINT>(indices.size()), indices.data(), firstIndex);
    }

    void RenderContext::DispatchCompute(std::uint32_t groupCountX, std::uint32_t groupCountY, std::uint32_t groupCountZ) {
        const std::uint32_t maxGroupCount = D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION;
        ENGINE_ASSERT(groupCountX <= maxGroupCount && groupCountY <= maxGroupCount && groupCountZ <= maxGroupCount,
            "RenderContext::DispatchCompute is called with more thread groups than D3D12 allows per dimension (65535).");
        if (groupCountX == 0 || groupCountY == 0 || groupCountZ == 0 || groupCountX > maxGroupCount || groupCountY > maxGroupCount || groupCountZ > maxGroupCount) {
            return;
        }
        // 遷移と UAV のバリアは、流す前に出し切る（Draw の前と同じ決まり）
        m_stateTracker.Flush(m_commandList);
        m_commandList->Dispatch(groupCountX, groupCountY, groupCountZ);
    }
} // namespace Engine
