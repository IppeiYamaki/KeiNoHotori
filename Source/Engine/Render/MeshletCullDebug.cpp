#include "Engine/Render/MeshletCullDebug.h"

#if ENGINE_DEBUG_TOOLS

#include <cstring>
#include <span>

#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Meshlets.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/ShaderConstants.h"

namespace Engine {
    namespace {
        /// @brief 数え札の COMMON と UNORDERED_ACCESS の間の遷移のバリアを、コマンドリストに直に出す（ResourceStateTracker の記録の順の状態を書かない。影の束と場面の束は
        ///        並べて記録するので、両方が同じ資源の状態を書くと決まり（7d の ③）を破る。数え札は束の中で必ず COMMON へ戻すので、どの束も COMMON から始まる）。
        void RecordStatsBarrier(ID3D12GraphicsCommandList* commandList, ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = resource;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = before;
            barrier.Transition.StateAfter = after;
            commandList->ResourceBarrier(1, &barrier);
        }

        /// @brief 数え札の語の数（区画 × 語）。
        constexpr std::uint32_t kStatsWordCount = static_cast<std::uint32_t>(MeshletCullSlot::Count) * kMeshletCullStatsSlotWords;
        /// @brief 同時に持つ読み戻しの札の数の上限（間隔ごとに 1 つなので、ふつうは 1〜2 つ）。
        constexpr std::size_t kMaxTickets = 4;
        /// @brief 区画の中の語の番号（HLSL の MESHLET_CULL_STATS_TESTED と MESHLET_CULL_STATS_OUTCOME + MESHLET_OUTCOME_*）。
        constexpr std::uint32_t kWordTested = 0;
        constexpr std::uint32_t kWordDrawn = 1;
        constexpr std::uint32_t kWordFrustum = 2;
        constexpr std::uint32_t kWordCone = 3;
        constexpr std::uint32_t kWordOccluded = 4;
        constexpr std::uint32_t kWordEarlier = 5;
    } // namespace

    MeshletCullDebug::Scope::Scope(RenderContext& context) : m_context(context), m_owner(context.m_viewFrame.m_meshletCullDebug) {}

    MeshletCullDebug::Scope::~Scope() {
        if (m_isUsed) {
            // GpuBuffer の状態の決まり（COMMON へ戻す。次のパスと次のフレームが、COMMON から移す）
            RecordStatsBarrier(m_context.m_commandList, m_owner->m_statsBuffer->GetResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
        }
    }

    std::uint32_t MeshletCullDebug::Scope::WriteBlock(MeshletCullSlot slot) {
        if (m_owner == nullptr || m_owner->m_statsBuffer == nullptr) {
            return kMeshletNoBuffer;
        }
        MeshletDebugGpu block;
        block.m_statsBuffer = m_owner->m_statsBuffer->GetUavIndex();
        block.m_statsByteOffset = static_cast<std::uint32_t>(slot) * kMeshletCullStatsSlotBytes;
        // 止めた視点は不透明の段だけ（影の AS は読まない）
        if (m_owner->m_frozenViewProjection && slot != MeshletCullSlot::Shadow) {
            block.m_flags = kMeshletDebugFlagFrozen;
            block.m_frozenViewProjection = *m_owner->m_frozenViewProjection;
            block.m_frozenCameraPosition[0] = m_owner->m_frozenCameraPosition.x;
            block.m_frozenCameraPosition[1] = m_owner->m_frozenCameraPosition.y;
            block.m_frozenCameraPosition[2] = m_owner->m_frozenCameraPosition.z;
        }
        const std::optional<UploadAllocation> allocation = m_context.m_device.GetUploadRing().TryAllocate(sizeof(MeshletDebugGpu), 16);
        if (!allocation) {
            return kMeshletNoBuffer; // 数えないだけ（リングの溢れは UploadRing が Error を出す）
        }
        std::memcpy(allocation->m_cpu, &block, sizeof(block));
        if (!m_isUsed) {
            m_isUsed = true;
            RecordStatsBarrier(m_context.m_commandList, m_owner->m_statsBuffer->GetResource(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        return static_cast<std::uint32_t>(allocation->m_offset);
    }

    MeshletCullDebug::~MeshletCullDebug() { Finalize(); }

    void MeshletCullDebug::Initialize(GraphicsDevice& device) {
        Finalize();
        m_device = &device;
        GpuBufferDesc desc;
        desc.m_kind = GpuBufferKind::Raw;
        desc.m_elementSize = 4;
        desc.m_elementCount = kStatsWordCount;
        desc.m_isUnorderedAccess = true;
        desc.m_name = L"MeshletCullStats";
        const std::vector<std::byte> zeros(static_cast<std::size_t>(kStatsWordCount) * 4, std::byte{ 0 });
        m_statsBuffer = GpuBuffer::Create(device, desc, zeros);
        m_readback.Initialize(device);
    }

    void MeshletCullDebug::Finalize() {
        for (const Ticket& ticket : m_tickets) {
            m_readback.Discard(ticket.m_ticket);
        }
        m_tickets.clear();
        m_readback.Finalize();
        m_statsBuffer.reset();
        m_device = nullptr;
        m_frame = 0;
        m_lastValues = {};
        m_lastFrame = 0;
        m_hasLastValues = false;
        m_stats = {};
        m_frozenViewProjection.reset();
    }

    void MeshletCullDebug::BeginMainView(const RenderView& view) {
        ++m_frame;
        PollReadback();
        if (!m_isFrozenRequested) {
            m_frozenViewProjection.reset();
        }
        else if (!m_frozenViewProjection) {
            m_frozenViewProjection = view.m_view * view.m_projection;
            m_frozenCameraPosition = view.m_position;
        }
    }

    void MeshletCullDebug::SetViewFrozen(bool isFrozen) { m_isFrozenRequested = isFrozen; }

    std::uint32_t MeshletCullDebug::GetCullFlagMask() const {
        return (m_isFrustumTestEnabled ? kMeshletCullFrustum : 0u) | (m_isConeTestEnabled ? kMeshletCullCone : 0u);
    }

    void MeshletCullDebug::RecordReadback(RenderContext& context) {
        if (m_statsBuffer == nullptr || m_frame % kReadbackInterval != 0 || m_tickets.size() >= kMaxTickets) {
            return;
        }
        const GpuReadbackTicket ticket = m_readback.RecordCopy(context.m_commandList, context.m_stateTracker, *m_statsBuffer);
        if (ticket.IsValid()) {
            m_tickets.push_back(Ticket{ ticket, m_frame });
        }
    }

    void MeshletCullDebug::PollReadback() {
        while (!m_tickets.empty()) {
            std::array<std::uint32_t, kStatsWordCount> values{};
            const GpuReadbackStatus status = m_readback.Poll(m_tickets.front().m_ticket, std::as_writable_bytes(std::span(values)));
            if (status == GpuReadbackStatus::Pending) {
                return;
            }
            const std::uint64_t frame = m_tickets.front().m_frame;
            m_tickets.erase(m_tickets.begin());
            if (status != GpuReadbackStatus::Ready) {
                continue;
            }
            // 前に読んだ値との差（足し続けるので、2^32 で回っても差は正しい）を、間のフレームの数で割る
            if (m_hasLastValues && frame > m_lastFrame) {
                const auto frames = static_cast<std::uint32_t>(frame - m_lastFrame);
                for (std::size_t slot = 0; slot < m_stats.m_slots.size(); ++slot) {
                    const auto word = [&](std::uint32_t index) {
                        const std::size_t at = slot * kMeshletCullStatsSlotWords + index;
                        return (values[at] - m_lastValues[at]) / frames;
                    };
                    MeshletCullCounts& counts = m_stats.m_slots[slot];
                    counts.m_tested = word(kWordTested);
                    counts.m_drawn = word(kWordDrawn);
                    counts.m_frustum = word(kWordFrustum);
                    counts.m_cone = word(kWordCone);
                    counts.m_occluded = word(kWordOccluded);
                    counts.m_drawnEarlier = word(kWordEarlier);
                }
                m_stats.m_isValid = true;
            }
            m_lastValues = values;
            m_lastFrame = frame;
            m_hasLastValues = true;
        }
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
