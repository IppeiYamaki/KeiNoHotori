#include "Engine/Render/WaterfallParticlePass.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include <d3d12.h>

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GpuMarkerScope.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Platform/Time.h"
#include "Engine/Render/GpuParticlePass.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Render/WaterfallItem.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    namespace {
        /// @brief 生む計算の資源の欄（WaterfallEmitCS の WATERFALL_EMIT_SLOT_* と同じ並び）。
        enum EmitSlot : std::uint32_t {
            kSlotParticles,
            kSlotFreeList,
            kSlotHits,
            kSlotCount,
        };
        static_assert(kSlotCount <= kComputeIndexCount, "the waterfall particle shader uses more resource indices than the compute root signature has.");

        /// @brief 1 群の数（WaterfallEmitCS の WATERFALL_EMIT_GROUP_SIZE と同じ）。
        constexpr std::uint32_t kGroupSize = 64;

        /// @brief 1 回に進める秒の上限（止まっていたフレームの後に、候補をまとめて生まない）。
        constexpr float kMaxDeltaTime = 0.1f;

        /// @brief 生む計算の定数（WaterfallEmitCS の WaterfallEmitBuffer と同じ並び。DX11-CB-001・002）。
        struct alignas(16) WaterfallEmitCB {
            std::uint32_t g_wfSeed = 0;
            std::uint32_t g_wfWaterfallCount = 0;
            std::uint32_t g_wfCandidateCount = 0;
            std::uint32_t g_wfMinFree = 0;
            std::array<Vector4, WaterfallParticlePass::kMaxWaterfalls> g_wfImpacts;    ///< 当たる線の真ん中の xyz、片側の幅
            std::array<Vector4, WaterfallParticlePass::kMaxWaterfalls> g_wfDirections; ///< 線の向きの x と z、落ちる向きの x と z
            std::array<Vector4, WaterfallParticlePass::kMaxWaterfalls> g_wfValues;     ///< 量、着く時の速さ、しぶきの終わりの番号（asuint）、霧の終わりの番号（asuint）
        };
        static_assert(sizeof(WaterfallEmitCB) == 16 + 16 * 3 * WaterfallParticlePass::kMaxWaterfalls && offsetof(WaterfallEmitCB, g_wfImpacts) == 16);
    } // namespace

    void WaterfallParticlePass::ComputeEmitCounts(std::span<const WaterfallItem> waterfalls, const Vector3& cameraPosition, float deltaTime,
        std::array<std::array<float, 2>, kMaxWaterfalls>& carry, std::array<EmitCounts, kMaxWaterfalls>& outCounts) {
        const float time = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, kMaxDeltaTime) : 0.0f;
        const std::size_t count = std::min<std::size_t>(waterfalls.size(), kMaxWaterfalls);
        std::array<std::array<float, 2>, kMaxWaterfalls> wanted{};
        float total = 0.0f;
        for (std::size_t index = 0; index < count; ++index) {
            const WaterfallItem& item = waterfalls[index];
            const Vector3 center = GetWaterfallImpactCenter(item.m_shape);
            const float distance = (center - cameraPosition).Length();
            const float distanceScale = std::isfinite(distance) ? std::clamp((kMaxDistance - distance) / (kMaxDistance - kFullDistance), 0.0f, 1.0f) : 0.0f;
            const float width = 2.0f * GetWaterfallImpactHalfWidth(item.m_shape);
            const float base = width * item.m_shape.m_amount * distanceScale;
            const std::array<float, 2> rates = { base * kSprayPerSecondPerMeter * item.m_look.m_sprayStrength, base * kMistPerSecondPerMeter * item.m_look.m_mistStrength };
            for (std::size_t kind = 0; kind < 2; ++kind) {
                // 生まない滝は、端数も捨てる（量を 0 にした後に、端数で 1 つ生まない）
                wanted[index][kind] = rates[kind] > 0.0f ? rates[kind] * time + carry[index][kind] : 0.0f;
                total += wanted[index][kind];
            }
        }
        const float scale = total > static_cast<float>(kMaxCandidatesPerFrame) ? static_cast<float>(kMaxCandidatesPerFrame) / total : 1.0f;
        for (std::size_t index = 0; index < kMaxWaterfalls; ++index) {
            std::array<std::uint32_t, 2> counts{};
            for (std::size_t kind = 0; kind < 2; ++kind) {
                const float scaled = index < count ? wanted[index][kind] * scale : 0.0f;
                counts[kind] = static_cast<std::uint32_t>(std::floor(scaled));
                // 上限で縮めたフレームは端数を持ち越さない（積もって次のフレームも縮むのを防ぐ）
                carry[index][kind] = scale < 1.0f ? 0.0f : scaled - static_cast<float>(counts[kind]);
            }
            outCounts[index].m_spray = counts[0];
            outCounts[index].m_mist = counts[1];
        }
    }

    WaterfallParticlePass::WaterfallParticlePass(GpuParticlePass& gpuParticles) : m_gpuParticles(&gpuParticles) {}

    WaterfallParticlePass::~WaterfallParticlePass() { Finalize(); }

    bool WaterfallParticlePass::Initialize([[maybe_unused]] GraphicsDevice& device, RenderSystem& renderSystem) {
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_emitShader = renderSystem.LoadEngineComputeShader("WaterfallEmitCS");
        if (m_emitShader == nullptr) {
            Finalize(); // Error は LoadEngineComputeShader が出す
            return false;
        }
        return true;
    }

    void WaterfallParticlePass::Finalize() {
        m_emitShader.reset();
        m_pipelineStates = nullptr;
    }

    void WaterfallParticlePass::PrepareFrame([[maybe_unused]] const RenderFrame& frame) { ++m_frameSerial; }

    void WaterfallParticlePass::Draw(RenderContext& context) {
        if (m_emitShader == nullptr || context.m_viewFrame.m_id != RenderViewId::Main || m_lastEmitFrame == m_frameSerial || !m_gpuParticles->IsReady()) {
            return;
        }
        m_lastEmitFrame = m_frameSerial;
        const std::span<const WaterfallItem> waterfalls = context.m_frame.m_queue.GetWaterfallItems();
        if (waterfalls.empty()) {
            m_carry = {};
            return;
        }
        std::array<EmitCounts, kMaxWaterfalls> counts{};
        ComputeEmitCounts(waterfalls, context.GetView().m_position, Time::GetDeltaTime(), m_carry, counts);
        WaterfallEmitCB constants;
        std::uint32_t end = 0;
        const std::size_t waterfallCount = std::min<std::size_t>(waterfalls.size(), kMaxWaterfalls);
        for (std::size_t index = 0; index < waterfallCount; ++index) {
            const WaterfallShape& shape = waterfalls[index].m_shape;
            const Vector3 center = GetWaterfallImpactCenter(shape);
            constants.g_wfImpacts[index] = Vector4(center.x, center.y, center.z, GetWaterfallImpactHalfWidth(shape));
            constants.g_wfDirections[index] = Vector4(shape.m_across.x, shape.m_across.z, shape.m_forward.x, shape.m_forward.z);
            const std::uint32_t sprayEnd = end + counts[index].m_spray;
            end = sprayEnd + counts[index].m_mist;
            constants.g_wfValues[index] = Vector4(shape.m_amount, shape.m_impactSpeed, std::bit_cast<float>(sprayEnd), std::bit_cast<float>(end));
        }
        if (end == 0) {
            return;
        }
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreateCompute(*m_emitShader);
        if (pipelineState == nullptr) {
            return; // Error は PipelineStateCache が出す
        }
        constants.g_wfSeed = ++m_seed;
        constants.g_wfWaterfallCount = static_cast<std::uint32_t>(waterfallCount);
        constants.g_wfCandidateCount = end;
        constants.g_wfMinFree = kMinFreeParticles;
        const GpuMarkerScope marker(context.m_device, context.m_commandList, L"WaterfallEmit");
        if (!context.BindComputePipeline(pipelineState) || !context.SetComputeConstants(std::as_bytes(std::span<const WaterfallEmitCB>(&constants, 1)))) {
            return;
        }
        GpuBuffer& particles = m_gpuParticles->GetParticles();
        GpuBuffer& freeList = m_gpuParticles->GetFreeList();
        GpuBuffer& hits = m_gpuParticles->GetHits();
        std::array<std::uint32_t, kSlotCount> indices{};
        indices[kSlotParticles] = particles.GetUavIndex();
        indices[kSlotFreeList] = freeList.GetUavIndex();
        indices[kSlotHits] = hits.GetUavIndex();
        ResourceStateTracker& tracker = context.m_stateTracker;
        for (GpuBuffer* buffer : { &particles, &freeList, &hits }) {
            tracker.Transition(buffer->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        tracker.Flush(context.m_commandList);
        context.SetComputeIndices(indices);
        context.DispatchCompute((end + kGroupSize - 1) / kGroupSize, 1, 1);
        // 霧（柔らかい縁の種類）も生むので、2 回目の描画も続ける（R の水しぶき）
        m_gpuParticles->MarkSoftEmitted();
        // 区切りの終わりにバッファを COMMON へ戻す（GpuBuffer の決まり。次の GpuParticlePass が UAV へ移して進める）
        for (GpuBuffer* buffer : { &particles, &freeList, &hits }) {
            tracker.Transition(buffer->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        }
        tracker.Flush(context.m_commandList);
    }
} // namespace Engine
