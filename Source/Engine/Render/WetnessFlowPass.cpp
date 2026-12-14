#include "Engine/Render/WetnessFlowPass.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GpuCompute.h"
#include "Engine/Graphics/GpuMarkerScope.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Render/GpuParticlePass.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshRaytracingResources.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Graphics/WetnessFlowResources.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/ShaderConstants.h"

namespace Engine {
    namespace {
        /// @brief 1 群の数（WetnessFlowCommon.hlsli の WETNESS_GROUP_SIZE と同じ）。
        constexpr std::uint32_t kWetnessFlowGroupSize = 64;

        /// @brief 資源の番号の欄（WetnessFlowCommon.hlsli の WETNESS_SLOT_* と同じ並び）。
        enum Slot : std::uint32_t {
            kSlotSourceVertices,
            kSlotIndices,
            kSlotSkinWeights,
            kSlotSkinRows,
            kSlotPositions,
            kSlotRepresentatives,
            kSlotValences,
            kSlotWater,
            kSlotDelta,
            kSlotRenderWater,
            kSlotHash,
            kSlotFlowDown,
            kSlotVelocities,
            kSlotParticles,
            kSlotParticleFreeList,
            kSlotParticleHits,
            kSlotCount,
        };
        static_assert(kSlotCount <= kComputeIndexCount, "the wetness flow shaders use more resource indices than the compute root signature has.");

        /// @brief 計算の定数（WetnessFlowCommon.hlsli の WetnessFlowBuffer と同じ並び。DX11-CB-001・002）。
        struct alignas(16) WetnessFlowCB {
            Matrix g_wetWorld;
            std::uint32_t g_wetVertexCount = 0;
            std::uint32_t g_wetIndexCount = 0;
            std::uint32_t g_wetHashCapacity = 0;
            std::uint32_t g_wetSkinRowsOffset = 0;
            std::uint32_t g_wetHasSkin = 0;
            float g_wetDeltaTime = 0.0f;
            float g_wetFlowRate = 0.0f;
            float g_wetDryRate = 0.0f;
            float g_wetRainRate = 0.0f;
            float g_wetVolumeRate = 0.0f;
            float g_wetImmersionRate = 0.0f;
            float g_wetWaterHeight = 0.0f;
            float g_wetWeldCellSize = 0.0f;
            std::uint32_t g_wetSplashCount = 0;
            std::uint32_t g_wetHasPrevious = 0;
            std::uint32_t g_wetCanDrip = 0;
            std::array<Vector4, kWetnessFlowMaxSplashes> g_wetSplashes{};
            Vector4 g_wetSplashAmounts;
        };
        static_assert(sizeof(WetnessFlowCB) == 208 && offsetof(WetnessFlowCB, g_wetVertexCount) == 64 && offsetof(WetnessFlowCB, g_wetWeldCellSize) == 112 &&
            offsetof(WetnessFlowCB, g_wetSplashes) == 128 && offsetof(WetnessFlowCB, g_wetSplashAmounts) == 192);

        /// @brief 段ごとの計算シェーダーの名前（EngineAssets/Shaders/<名前>.hlsl。Stage の順）。
        constexpr std::array<std::string_view, 8> kShaderNames = {
            "WetnessFlowClearCS",
            "WetnessFlowWeldCS",
            "WetnessFlowRepresentCS",
            "WetnessFlowValenceCS",
            "WetnessFlowPositionsCS",
            "WetnessFlowTransferCS",
            "WetnessFlowApplyCS",
            "WetnessFlowResolveCS",
        };
    } // namespace

    WetnessFlowPass::WetnessFlowPass(GpuParticlePass& gpuParticles) : m_gpuParticles(&gpuParticles) {}

    WetnessFlowPass::~WetnessFlowPass() { Finalize(); }

    bool WetnessFlowPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        static_assert(kShaderNames.size() == kStageCount, "every stage needs a compute shader.");
        if (m_device != nullptr) {
            return true;
        }
        m_device = &device;
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        for (std::size_t stage = 0; stage < kStageCount; ++stage) {
            m_shaders[stage] = renderSystem.LoadEngineComputeShader(kShaderNames[stage]);
            if (m_shaders[stage] == nullptr) {
                Finalize(); // Error は LoadEngineComputeShader が出す
                return false;
            }
        }
        return true;
    }

    void WetnessFlowPass::Finalize() {
        m_shaders = {};
        m_pipelineStates = nullptr;
        m_device = nullptr;
    }

    void WetnessFlowPass::PrepareFrame(const RenderFrame& frame) {
        ++m_frameSerial;
        if (m_device == nullptr) {
            return;
        }
        // バッファはフレームの外で作る（初めの中身は無いので待たない。作れなかった物は、このフレームは流さない）
        for (const WetnessFlowItem& item : frame.m_queue.GetWetnessFlowItems()) {
            if (item.m_resources != nullptr && item.m_mesh != nullptr) {
                static_cast<void>(item.m_resources->EnsureCreated(*m_device, *item.m_mesh));
            }
        }
    }

    void WetnessFlowPass::Draw(RenderContext& context) {
        // 計算はメインの視点で 1 回だけ（ほかの視点は、同じ描く水を読む）
        if (context.m_viewFrame.m_id != RenderViewId::Main || m_device == nullptr) {
            return;
        }
        const std::span<const WetnessFlowItem> items = context.m_frame.m_queue.GetWetnessFlowItems();
        if (items.empty()) {
            return;
        }
        GpuMarkerScope marker(*m_device, context.m_commandList, L"WetnessFlow");
        for (const WetnessFlowItem& item : items) {
            RecordItem(context, item);
        }
    }

    bool WetnessFlowPass::Dispatch(RenderContext& context, Stage stage, std::span<const std::byte> constants, std::span<const std::uint32_t> indices, std::uint32_t count) {
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreateCompute(*m_shaders[stage]);
        if (pipelineState == nullptr || !context.BindComputePipeline(pipelineState) || !context.SetComputeConstants(constants)) {
            return false;
        }
        const std::uint32_t groupCount = (count + kWetnessFlowGroupSize - 1) / kWetnessFlowGroupSize;
        if (groupCount > kGpuComputeMaxGroupCount) {
            return false; // WetnessFlowResources::kMaxVertexCount で入る数にしてある（念のため）
        }
        context.SetComputeIndices(indices);
        context.DispatchCompute(groupCount);
        return true;
    }

    void WetnessFlowPass::RecordItem(RenderContext& context, const WetnessFlowItem& item) {
        WetnessFlowResources* const resources = item.m_resources;
        if (resources == nullptr || item.m_mesh == nullptr || !resources->IsCreated() || resources->GetLastStepFrame() == m_frameSerial ||
            resources->GetVertexCount() != item.m_mesh->GetVertexCount()) {
            return;
        }
        resources->SetLastStepFrame(m_frameSerial);
        // Mesh の頂点とインデックスの生の SRV（レイの影と同じ物。無ければ作る）
        MeshRaytracingResources& meshViews = item.m_mesh->GetRaytracingResources();
        if (!meshViews.EnsureViews(*m_device, *item.m_mesh)) {
            return;
        }
        const bool hasSkin = !item.m_skinRows.empty() && resources->GetSkinWeightSrvIndex() != 0;
        // スキンの行をリングに写す（リング全体の生の SRV で、頭からのバイトの位置で読む。物の表と同じ形。FW12-GPU-004）
        std::uint32_t skinRowsOffset = 0;
        if (hasSkin) {
            const std::uint64_t bytes = item.m_skinRows.size_bytes();
            const std::optional<UploadAllocation> allocation = m_device->GetUploadRing().TryAllocate(bytes);
            if (!allocation) {
                return; // 溢れの Error は UploadRing が出す
            }
            std::memcpy(allocation->m_cpu, item.m_skinRows.data(), bytes);
            skinRowsOffset = m_device->GetUploadRingByteOffset(allocation->m_gpu);
        }
        WetnessFlowCB constants;
        constants.g_wetWorld = item.m_world;
        constants.g_wetVertexCount = resources->GetVertexCount();
        constants.g_wetIndexCount = item.m_mesh->GetIndexCount();
        constants.g_wetHashCapacity = resources->GetHashCapacity();
        constants.g_wetSkinRowsOffset = skinRowsOffset;
        constants.g_wetHasSkin = hasSkin ? 1u : 0u;
        constants.g_wetDeltaTime = item.m_deltaTime;
        constants.g_wetFlowRate = item.m_flowRate;
        constants.g_wetDryRate = item.m_dryRate;
        constants.g_wetRainRate = item.m_rainRate;
        constants.g_wetVolumeRate = item.m_volumeRate;
        constants.g_wetImmersionRate = item.m_immersionRate;
        constants.g_wetWaterHeight = item.m_waterHeight;
        constants.g_wetWeldCellSize = item.m_weldCellSize;
        constants.g_wetSplashCount = std::min(item.m_splashCount, kWetnessFlowMaxSplashes);
        for (std::uint32_t i = 0; i < kWetnessFlowMaxSplashes; ++i) {
            constants.g_wetSplashes[i] = item.m_splashes[i];
        }
        constants.g_wetSplashAmounts = Vector4(item.m_splashAmounts[0], item.m_splashAmounts[1], item.m_splashAmounts[2], item.m_splashAmounts[3]);
        // 滴の粒の列（列ができていて、滴の当たりを受ける入れ物があるときだけ生む。wt4）
        const bool canDrip = m_gpuParticles->IsReady() && item.m_dripHits != nullptr;
        constants.g_wetHasPrevious = resources->HasPreviousPositions() ? 1u : 0u;
        constants.g_wetCanDrip = canDrip ? 1u : 0u;
        const std::span<const std::byte> constantBytes = std::as_bytes(std::span<const WetnessFlowCB>(&constants, 1));

        std::array<std::uint32_t, kSlotCount> indices{};
        indices[kSlotSourceVertices] = meshViews.GetVertexBufferSrvIndex();
        indices[kSlotIndices] = meshViews.GetIndexBufferSrvIndex();
        indices[kSlotSkinWeights] = resources->GetSkinWeightSrvIndex();
        indices[kSlotSkinRows] = m_device->GetUploadRingSrvIndex();
        indices[kSlotPositions] = resources->GetPositions().GetUavIndex();
        indices[kSlotRepresentatives] = resources->GetRepresentatives().GetUavIndex();
        indices[kSlotValences] = resources->GetValences().GetUavIndex();
        indices[kSlotWater] = resources->GetWater().GetUavIndex();
        indices[kSlotDelta] = resources->GetDelta().GetUavIndex();
        indices[kSlotRenderWater] = resources->GetRenderWater().GetUavIndex();
        indices[kSlotHash] = resources->GetHash().GetUavIndex();
        indices[kSlotFlowDown] = resources->GetFlowDown().GetUavIndex();
        indices[kSlotVelocities] = resources->GetVelocities().GetUavIndex();
        if (canDrip) {
            indices[kSlotParticles] = m_gpuParticles->GetParticles().GetUavIndex();
            indices[kSlotParticleFreeList] = m_gpuParticles->GetFreeList().GetUavIndex();
            indices[kSlotParticleHits] = m_gpuParticles->GetHits().GetUavIndex();
        }

        // 書くバッファを UAV へ移し、段の間に UAV のバリアを置く（前の段の書き込みを、次の段が読む）
        ResourceStateTracker& tracker = context.m_stateTracker;
        std::vector<GpuBuffer*> buffers = { &resources->GetPositions(), &resources->GetRepresentatives(), &resources->GetValences(), &resources->GetWater(),
            &resources->GetDelta(), &resources->GetRenderWater(), &resources->GetHash(), &resources->GetFlowDown(), &resources->GetVelocities() };
        if (canDrip) {
            buffers.insert(buffers.end(), { &m_gpuParticles->GetParticles(), &m_gpuParticles->GetFreeList(), &m_gpuParticles->GetHits() });
        }
        for (GpuBuffer* buffer : buffers) {
            tracker.Transition(buffer->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        tracker.Flush(context.m_commandList);
        const auto barrier = [&]() {
            for (const GpuBuffer* buffer : buffers) {
                tracker.UnorderedAccessBarrier(buffer->GetTrackedResource());
            }
            tracker.Flush(context.m_commandList);
        };
        const std::uint32_t vertexCount = resources->GetVertexCount();
        const std::uint32_t triangleCount = item.m_mesh->GetIndexCount() / 3;
        bool isRecorded = true;
        if (!resources->IsWelded()) {
            // 初めの 1 回: 空にする → 鍵を入れる → 代表を決める → 触れる数を数える
            isRecorded = Dispatch(context, kStageClear, constantBytes, indices, std::max(vertexCount, resources->GetHashCapacity()));
            barrier();
            isRecorded = isRecorded && Dispatch(context, kStageWeld, constantBytes, indices, vertexCount);
            barrier();
            isRecorded = isRecorded && Dispatch(context, kStageRepresent, constantBytes, indices, vertexCount);
            barrier();
            isRecorded = isRecorded && Dispatch(context, kStageValence, constantBytes, indices, triangleCount);
            barrier();
            if (isRecorded) {
                resources->MarkWelded();
            }
        }
        if (isRecorded && resources->IsWelded()) {
            // 毎フレーム: 位置 → 渡す → 足す → 写す
            isRecorded = Dispatch(context, kStagePositions, constantBytes, indices, vertexCount);
            if (isRecorded) {
                resources->MarkPreviousPositions();
            }
            barrier();
            isRecorded = isRecorded && Dispatch(context, kStageTransfer, constantBytes, indices, triangleCount);
            barrier();
            isRecorded = isRecorded && Dispatch(context, kStageApply, constantBytes, indices, vertexCount);
            barrier();
            isRecorded = isRecorded && Dispatch(context, kStageResolve, constantBytes, indices, vertexCount);
        }
        if (isRecorded && canDrip) {
            m_gpuParticles->MarkEmitted();
            m_gpuParticles->SetHitTarget(item.m_dripHits);
        }
        // 区切りの終わりにバッファを COMMON へ戻す（GpuBuffer の決まり。頂点のシェーダーは COMMON のまま描く水と流れの下の向きを読む）
        for (GpuBuffer* buffer : buffers) {
            tracker.Transition(buffer->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        }
        // 流せなかった段がある（PSO か定数のリングの溢れ。Error はそれぞれが出す）フレームは、描く水が前のフレームの値のまま
        tracker.Flush(context.m_commandList);
        static_cast<void>(isRecorded);
    }
} // namespace Engine
