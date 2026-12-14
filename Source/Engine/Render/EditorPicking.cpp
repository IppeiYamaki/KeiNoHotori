#include "Engine/Render/EditorPicking.h"

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <cstring>
#include <utility>

namespace Engine {
    EditorPicking::~EditorPicking() { Finalize(); }

    void EditorPicking::Initialize(GraphicsDevice& device) { m_readback.Initialize(device); }

    void EditorPicking::Finalize() {
        CancelPick();
        m_highlightOwners.clear();
        m_readback.Finalize();
    }

    std::uint64_t EditorPicking::RequestPick(std::uint32_t x, std::uint32_t y) {
        // 前の頼みは捨てる（読み戻しを待っている物の結果は、もう要らない）
        DiscardInFlight();
        const std::uint64_t id = m_nextRequestId++;
        m_request = EditorPickRequest{ id, x, y };
        return id;
    }

    void EditorPicking::CancelPick() {
        m_request.reset();
        DiscardInFlight();
    }

    std::optional<EditorPickResult> EditorPicking::PollResult() {
        if (!m_inFlight) {
            return std::nullopt;
        }
        std::array<std::byte, sizeof(std::uint32_t)> bytes{};
        switch (m_readback.Poll(m_inFlight->m_ticket, bytes)) {
        case GpuReadbackStatus::Pending:
            return std::nullopt;
        case GpuReadbackStatus::Lost:
            // 札はもう無い（Poll が手放した）。結果は出さない
            m_inFlight.reset();
            return std::nullopt;
        case GpuReadbackStatus::Ready:
            break;
        }
        std::uint32_t pickId = 0;
        std::memcpy(&pickId, bytes.data(), sizeof(pickId));
        EditorPickResult result{ m_inFlight->m_requestId, ResolvePickId(pickId, m_inFlight->m_owners) };
        m_inFlight.reset();
        return result;
    }

    std::optional<EditorPickRequest> EditorPicking::TakeRequest() {
        std::optional<EditorPickRequest> request = m_request;
        m_request.reset();
        return request;
    }

    void EditorPicking::RecordReadback(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, TrackedResource& idTexture, const EditorPickRequest& request,
        std::vector<EditorPickOwner> owners) {
        DiscardInFlight();
        const GpuReadbackTicket ticket = m_readback.RecordCopyTexel(commandList, tracker, idTexture, request.m_x, request.m_y);
        if (!ticket.IsValid()) {
            return; // 記録できなかった（Error か Warn は GpuReadback が出してある）。この頼みの結果は出さない
        }
        m_inFlight = InFlight{ ticket, request.m_id, std::move(owners) };
    }

    void EditorPicking::SetHighlightOwners(std::span<const EditorPickOwner> owners) { m_highlightOwners.assign(owners.begin(), owners.end()); }

    EditorPickOwner EditorPicking::ResolvePickId(std::uint32_t pickId, std::span<const EditorPickOwner> owners) {
        if (pickId == 0 || pickId > owners.size()) {
            return {};
        }
        return owners[pickId - 1];
    }

    void EditorPicking::DiscardInFlight() {
        if (m_inFlight) {
            m_readback.Discard(m_inFlight->m_ticket);
            m_inFlight.reset();
        }
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
