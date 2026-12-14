#include "Engine/Graphics/GpuCompute.h"

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GpuReadback.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    // 頼みが切り出す量は、UploadRing が切り出すのと同じ境界で数える（GpuBuffer::RecordWrite と RenderContext::SetComputeConstants は、既定の境界で切り出す）
    static_assert(kGpuComputeUploadAlignment == UploadRing::kDefaultAlignment);

    namespace {
        [[nodiscard]] constexpr std::uint64_t AlignUp(std::uint64_t value, std::uint64_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }
    } // namespace

    GpuCompute::GpuCompute() = default;

    GpuCompute::~GpuCompute() { Finalize(); }

    void GpuCompute::Initialize(GraphicsDevice& device) {
        m_device = &device;
        m_ownerThread = std::this_thread::get_id();
        // 1 フレームの予算は、UploadRing の区画の 1 / kUploadBudgetDivisor（残りは、後のパスが残りを数えずに切り出す定数と骨の行などの分。FW12-GPU-004）
        m_uploadBudgetBytes = device.GetUploadRing().GetBytesPerFrame() / kUploadBudgetDivisor;
        ENGINE_ASSERT(m_uploadBudgetBytes >= kGpuComputeMaxConstantsBytes, "GpuCompute::Initialize is called before the upload ring is created (the budget must hold one set of constants).");
        m_readback = std::make_unique<GpuReadback>();
        m_readback->Initialize(device);
    }

    void GpuCompute::Finalize() {
        m_commands.clear();
        m_pendingUploadBytes = 0;
        m_uploadBudgetBytes = 0;
        m_hasWarnedFull = false;
        m_readbackRequests.clear();
        if (m_readback) {
            m_readback->Finalize();
            m_readback.reset();
        }
        m_device = nullptr;
        m_ownerThread = {};
    }

    GpuReadback& GpuCompute::GetReadback() {
        ENGINE_ASSERT(m_readback != nullptr, "GpuCompute is not initialized.");
        return *m_readback;
    }

    bool GpuCompute::IsOnOwnerThread() const { return m_device == nullptr || std::this_thread::get_id() == m_ownerThread; }

    bool GpuCompute::IsDeviceLost() const { return m_device != nullptr && m_device->IsDeviceLost(); }

    std::shared_ptr<GpuBuffer> GpuCompute::CreateBuffer(const GpuBufferDesc& desc, std::span<const std::byte> initialData) {
        ENGINE_ASSERT(m_device != nullptr, "GpuCompute is not initialized.");
        ENGINE_ASSERT(IsOnOwnerThread(), "GpuCompute::CreateBuffer is called from a thread other than the one that initialized it (main thread only).");
        if (m_device == nullptr) {
            return nullptr;
        }
        return GpuBuffer::Create(*m_device, desc, initialData);
    }

    bool GpuCompute::CanPush(std::uint64_t uploadBytes) {
        const bool isCountFull = m_commands.size() >= kMaxCommandCount;
        const bool isBudgetFull = m_pendingUploadBytes + uploadBytes > m_uploadBudgetBytes;
        if (!isCountFull && !isBudgetFull) {
            return true;
        }
        // 溢れている間は 1 回だけ出す（頼みのたびに出すと、毎フレーム積む Component が行を増やし続ける。次に記録されて空いたら、また出す）
        if (!m_hasWarnedFull) {
            ENGINE_LOG_WARN(std::format("GPU compute requests are dropped because {} requests with {} bytes of uploads are waiting ({} requests and {} bytes at most; "
                                        "they are recorded in the next drawn frame; further drops are not reported until then).",
                m_commands.size(), m_pendingUploadBytes, kMaxCommandCount, m_uploadBudgetBytes));
            m_hasWarnedFull = true;
        }
        return false;
    }

    bool GpuCompute::Upload(const std::shared_ptr<GpuBuffer>& buffer, std::span<const std::byte> bytes, std::uint64_t offset) {
        ENGINE_ASSERT(IsOnOwnerThread(), "GpuCompute::Upload is called from a thread other than the one that initialized it (main thread only).");
        if (m_device == nullptr) {
            ENGINE_LOG_ERROR("failed: GpuCompute::Upload is called before GpuCompute is initialized.");
            return false;
        }
        if (buffer == nullptr || bytes.empty()) {
            ENGINE_LOG_ERROR("failed: GpuCompute::Upload needs a buffer and bytes.");
            return false;
        }
        if (offset > buffer->GetByteSize() || bytes.size() > buffer->GetByteSize() - offset) {
            ENGINE_LOG_ERROR(std::format("failed: GpuCompute::Upload is out of range (offset {}, {} bytes, buffer {} bytes).", offset, bytes.size(), buffer->GetByteSize()));
            return false;
        }
        // 1 回の写しが予算を超える物は、いつまでも記録できないので、頼みのときに断る（予算より大きい頼みを列の頭に置くと、後の頼みが全部止まる）
        const std::uint64_t uploadBytes = AlignUp(bytes.size(), kGpuComputeUploadAlignment);
        if (uploadBytes > m_uploadBudgetBytes) {
            ENGINE_LOG_ERROR(std::format("failed: GpuCompute::Upload of {} bytes exceeds the upload budget of a frame ({} bytes). Pass large contents as the initial data of "
                                         "CreateBuffer, or split them over frames.",
                bytes.size(), m_uploadBudgetBytes));
            return false;
        }
        if (!CanPush(uploadBytes)) {
            return false;
        }
        Command command;
        command.m_kind = Command::Kind::Upload;
        command.m_buffer = buffer;
        command.m_bytes.assign(bytes.begin(), bytes.end());
        command.m_offset = offset;
        m_commands.push_back(std::move(command));
        m_pendingUploadBytes += uploadBytes;
        return true;
    }

    bool GpuCompute::Dispatch(GpuComputeDispatch dispatch) {
        ENGINE_ASSERT(IsOnOwnerThread(), "GpuCompute::Dispatch is called from a thread other than the one that initialized it (main thread only).");
        if (m_device == nullptr) {
            ENGINE_LOG_ERROR("failed: GpuCompute::Dispatch is called before GpuCompute is initialized.");
            return false;
        }
        if (dispatch.m_shader == nullptr || !dispatch.m_shader->IsLoaded()) {
            ENGINE_LOG_ERROR("failed: GpuCompute::Dispatch needs a loaded compute shader.");
            return false;
        }
        if (dispatch.m_constants.size() > kGpuComputeMaxConstantsBytes) {
            ENGINE_LOG_ERROR(std::format("failed: the compute constants are too large ({} bytes, {} at most; {}).", dispatch.m_constants.size(), kGpuComputeMaxConstantsBytes, dispatch.m_shader->GetName()));
            return false;
        }
        // CS の b11 の cbuffer より短い定数は断る（ルート CBV は大きさを持たず、CS は cbuffer の大きさまで読むので、短いとリングの後ろの値を読む。
        // cbuffer の大きさは 16 の倍数なので、渡した大きさを 16 に切り上げて比べる。大きさが分かるのは、読み込みでリフレクションをした Debug の道具があるときだけ）
        if (const std::optional<std::uint32_t> constantsByteSize = dispatch.m_shader->GetConstantsByteSize()) {
            if (AlignUp(dispatch.m_constants.size(), 16) < *constantsByteSize) {
                ENGINE_LOG_ERROR(std::format("failed: the compute constants are shorter than the constant buffer of the compute shader ({} bytes given, {} bytes read; {}).",
                    dispatch.m_constants.size(), *constantsByteSize, dispatch.m_shader->GetName()));
                return false;
            }
        }
        if (dispatch.m_groupCountX > kGpuComputeMaxGroupCount || dispatch.m_groupCountY > kGpuComputeMaxGroupCount || dispatch.m_groupCountZ > kGpuComputeMaxGroupCount) {
            ENGINE_LOG_ERROR(std::format("failed: the thread group counts of a dispatch are too large ({} x {} x {}, {} at most per dimension; {}).", dispatch.m_groupCountX,
                dispatch.m_groupCountY, dispatch.m_groupCountZ, kGpuComputeMaxGroupCount, dispatch.m_shader->GetName()));
            return false;
        }
        for (const std::shared_ptr<GpuBuffer>& buffer : dispatch.m_writeBuffers) {
            if (buffer == nullptr || !buffer->IsUnorderedAccess()) {
                ENGINE_LOG_ERROR(std::format("failed: a buffer written by the compute shader must allow unordered access ({}).", dispatch.m_shader->GetName()));
                return false;
            }
            const bool isAlsoRead = std::ranges::any_of(dispatch.m_readBuffers, [&](const std::shared_ptr<GpuBuffer>& read) { return read == buffer; });
            if (isAlsoRead) {
                ENGINE_LOG_ERROR(std::format("failed: a buffer is listed as both written and read; list it only in the written buffers ({}).", dispatch.m_shader->GetName()));
                return false;
            }
        }
        for (const std::shared_ptr<GpuBuffer>& buffer : dispatch.m_readBuffers) {
            if (buffer == nullptr) {
                ENGINE_LOG_ERROR(std::format("failed: a read buffer is null ({}).", dispatch.m_shader->GetName()));
                return false;
            }
        }
        // 定数は 256 の境界に切り上げて置く（空でも 0 を 256 バイト置く。RenderContext::SetComputeConstants）
        const std::uint64_t uploadBytes = AlignUp(std::max<std::uint64_t>(dispatch.m_constants.size(), 1), kGpuComputeUploadAlignment);
        if (!CanPush(uploadBytes)) {
            return false;
        }
        Command command;
        command.m_kind = Command::Kind::Dispatch;
        command.m_dispatch = std::move(dispatch);
        m_commands.push_back(std::move(command));
        m_pendingUploadBytes += uploadBytes;
        return true;
    }

    GpuComputeReadbackHandle GpuCompute::RequestReadback(const std::shared_ptr<GpuBuffer>& buffer) {
        ENGINE_ASSERT(IsOnOwnerThread(), "GpuCompute::RequestReadback is called from a thread other than the one that initialized it (main thread only).");
        if (m_device == nullptr) {
            ENGINE_LOG_ERROR("failed: GpuCompute::RequestReadback is called before GpuCompute is initialized.");
            return {};
        }
        if (buffer == nullptr) {
            ENGINE_LOG_ERROR("failed: GpuCompute::RequestReadback needs a buffer.");
            return {};
        }
        if (!CanPush(0)) { // 読み戻しは READBACK のバッファへ写すので、UploadRing は使わない
            return {};
        }
        const std::uint64_t id = m_nextReadbackId++;
        Command command;
        command.m_kind = Command::Kind::Readback;
        command.m_buffer = buffer;
        command.m_readbackId = id;
        m_commands.push_back(std::move(command));
        m_readbackRequests.push_back(ReadbackRequest{ id, {} });
        return GpuComputeReadbackHandle{ id };
    }

    GpuReadbackStatus GpuCompute::PollReadback(const GpuComputeReadbackHandle& handle, std::span<std::byte> outBytes) {
        ENGINE_ASSERT(IsOnOwnerThread(), "GpuCompute::PollReadback is called from a thread other than the one that initialized it (main thread only).");
        const auto found = std::ranges::find(m_readbackRequests, handle.m_id, &ReadbackRequest::m_id);
        if (!handle.IsValid() || found == m_readbackRequests.end()) {
            return GpuReadbackStatus::Lost;
        }
        if (!found->m_ticket.IsValid()) {
            return GpuReadbackStatus::Pending; // まだ記録していない（次の描くフレームで記録する）
        }
        if (m_readback == nullptr) {
            return GpuReadbackStatus::Lost;
        }
        const GpuReadbackStatus status = m_readback->Poll(found->m_ticket, outBytes);
        if (status != GpuReadbackStatus::Pending) {
            m_readbackRequests.erase(found);
        }
        return status;
    }

    void GpuCompute::DiscardReadback(const GpuComputeReadbackHandle& handle) {
        ENGINE_ASSERT(IsOnOwnerThread(), "GpuCompute::DiscardReadback is called from a thread other than the one that initialized it (main thread only).");
        const auto found = std::ranges::find(m_readbackRequests, handle.m_id, &ReadbackRequest::m_id);
        if (!handle.IsValid() || found == m_readbackRequests.end()) {
            return;
        }
        if (m_readback != nullptr) {
            m_readback->Discard(found->m_ticket);
        }
        m_readbackRequests.erase(found);
        // まだ記録していない頼みも取り消す（読み戻しの頼みは UploadRing を使わないので、ためた量は変わらない）
        std::erase_if(m_commands, [&](const Command& command) { return command.m_kind == Command::Kind::Readback && command.m_readbackId == handle.m_id; });
    }

    std::vector<GpuCompute::Command> GpuCompute::TakeCommands() {
        ENGINE_ASSERT(IsOnOwnerThread(), "GpuCompute::TakeCommands is called from a thread other than the one that initialized it (main thread only).");
        m_hasWarnedFull = false;
        m_pendingUploadBytes = 0;
        return std::exchange(m_commands, {});
    }

    void GpuCompute::BindReadbackTicket(std::uint64_t readbackId, const GpuReadbackTicket& ticket) {
        const auto found = std::ranges::find(m_readbackRequests, readbackId, &ReadbackRequest::m_id);
        if (found == m_readbackRequests.end()) {
            if (m_readback != nullptr) {
                m_readback->Discard(ticket); // 記録の間に捨てられた札
            }
            return;
        }
        found->m_ticket = ticket;
        if (!ticket.IsValid()) {
            m_readbackRequests.erase(found); // 記録できなかった（Error か Warn は GpuReadback が出した）。次の PollReadback は Lost
        }
    }
} // namespace Engine
