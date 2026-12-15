#include "Engine/Render/OcclusionCulling.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/FrustumCulling.h"
#include "Engine/Render/HiZPass.h"
#include "Engine/Render/MeshletCullDebug.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderItemDrawer.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 資源の番号（b12）の並び（OcclusionCullCS.hlsl の OCCLUSION_SLOT_* と同じ）。
        constexpr std::uint32_t kSlotRing = 0;
        constexpr std::uint32_t kSlotHistory = 1;
        constexpr std::uint32_t kSlotCommands = 2;
        constexpr std::uint32_t kSlotCounts = 3;
        constexpr std::uint32_t kSlotStats = 4;
        constexpr std::uint32_t kSlotHiZ = 5;
        constexpr std::uint32_t kIndexCount = 6;
        static_assert(kIndexCount <= kComputeIndexCount, "the occlusion cull shader uses more resource indices than the compute root signature has.");
        /// @brief 数え札の数（候補、1 段目、2 段目、遮蔽で外した）。
        constexpr std::uint32_t kStatsCount = 4;
        /// @brief バッファを作るときの最小の大きさ。
        constexpr std::uint32_t kMinCommandCapacity = 1024;
        constexpr std::uint32_t kMinGroupCapacity = 256;
        constexpr std::uint32_t kMinHistoryCapacity = 1024;
        /// @brief 読み戻しの札の上限（数フレーム分）。
        constexpr std::size_t kMaxStatsTickets = 4;
        /// @brief 数を読み戻す間隔（メインの視点の 2 段目の回数。DOD-2 の ⑧''）。GpuReadback は読み戻すたびに資源を作り、手放すので、毎フレーム読むと
        ///        CPU が約 0.45 ms 重くなる（RTX の LOD の場面で測った。LT12 plan09/plan_dod8pp.md の 9）。数は Debug の窓と終わりの平均にしか使わない。
        constexpr std::uint64_t kStatsReadbackInterval = 30;
        /// @brief 鍵の枠を手放す間隔（BeginView の回数）。
        constexpr std::uint64_t kCollectInterval = 60;
        /// @brief 1 回の計算の群の数の上限（D3D12 の 1 つの軸の上限）。
        constexpr std::uint32_t kMaxDispatchGroups = 65535;

        [[nodiscard]] std::uint32_t RoundUpPowerOfTwo(std::uint32_t value, std::uint32_t minimum) {
            std::uint32_t size = minimum;
            while (size < value && size < (1u << 30u)) {
                size *= 2;
            }
            return size;
        }

        [[nodiscard]] std::unique_ptr<GpuBuffer> CreateRawBuffer(GraphicsDevice& device, std::uint32_t wordCount, const wchar_t* name, bool shouldZero) {
            GpuBufferDesc desc;
            desc.m_kind = GpuBufferKind::Raw;
            desc.m_elementSize = 4;
            desc.m_elementCount = wordCount;
            desc.m_isUnorderedAccess = true;
            desc.m_name = name;
            if (!shouldZero) {
                return GpuBuffer::Create(device, desc);
            }
            const std::vector<std::byte> zeros(static_cast<std::size_t>(wordCount) * 4, std::byte{ 0 });
            return GpuBuffer::Create(device, desc, zeros);
        }

        /// @brief 鍵とサブメッシュの番号を混ぜた値（0 にしない）。
        [[nodiscard]] std::uint64_t MixSlotKey(std::uint64_t key, std::uint32_t subMeshIndex) {
            const std::uint64_t mixed = key ^ (static_cast<std::uint64_t>(subMeshIndex + 1) * 0xC2B2AE3D27D4EB4Full);
            return mixed != 0 ? mixed : 1;
        }

        /// @brief ビューの行列の前（ワールドの +z の向き）。
        [[nodiscard]] Vector3 GetViewForward(const Matrix& view) { return Vector3(view.Get(0, 2), view.Get(1, 2), view.Get(2, 2)); }
    } // namespace

    OcclusionSlotTable::Result OcclusionSlotTable::FindOrAdd(std::uint64_t key, std::uint32_t subMeshIndex, std::uint64_t tick) {
        const std::uint64_t mixed = MixSlotKey(key, subMeshIndex);
        if (const auto found = m_slots.find(mixed); found != m_slots.end()) {
            m_lastSeen[found->second] = tick;
            return { found->second, false };
        }
        std::uint32_t slot = 0;
        if (!m_freeSlots.empty()) {
            slot = m_freeSlots.back();
            m_freeSlots.pop_back();
            m_keys[slot] = mixed;
            m_lastSeen[slot] = tick;
        }
        else {
            slot = static_cast<std::uint32_t>(m_lastSeen.size());
            m_keys.push_back(mixed);
            m_lastSeen.push_back(tick);
        }
        m_slots.emplace(mixed, slot);
        return { slot, true };
    }

    void OcclusionSlotTable::Collect(std::uint64_t tick) {
        for (std::uint32_t slot = 0; slot < m_lastSeen.size(); ++slot) {
            if (m_keys[slot] == 0 || tick - m_lastSeen[slot] <= kOcclusionSlotLifetime) {
                continue;
            }
            m_slots.erase(m_keys[slot]);
            m_keys[slot] = 0;
            m_freeSlots.push_back(slot);
        }
    }

    void OcclusionSlotTable::Clear() {
        m_slots.clear();
        m_keys.clear();
        m_lastSeen.clear();
        m_freeSlots.clear();
    }

    OcclusionCulling::~OcclusionCulling() { Finalize(); }

    bool OcclusionCulling::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        m_device = &device;
        m_renderSystem = &renderSystem;
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_cullShader = renderSystem.LoadEngineComputeShader("OcclusionCullCS");
        if (m_cullShader == nullptr) {
            Finalize();
            return false; // Error は LoadEngineComputeShader が出す
        }
        // 命令の形: b1 の物の番号（ルート定数 1 つ）と DrawIndexedInstanced の引数（ルートの引数を変えるので、描画のルートシグネチャを渡す）
        std::array<D3D12_INDIRECT_ARGUMENT_DESC, 2> arguments{};
        arguments[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
        arguments[0].Constant.RootParameterIndex = kRootParameterObjectConstants;
        arguments[0].Constant.DestOffsetIn32BitValues = kObjectIndexConstant;
        arguments[0].Constant.Num32BitValuesToSet = 1;
        arguments[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
        D3D12_COMMAND_SIGNATURE_DESC signatureDesc{};
        signatureDesc.ByteStride = sizeof(OcclusionDrawCommand);
        signatureDesc.NumArgumentDescs = static_cast<UINT>(arguments.size());
        signatureDesc.pArgumentDescs = arguments.data();
        const HRESULT result = device.GetDevice()->CreateCommandSignature(&signatureDesc, renderSystem.GetRootSignature().Get(), IID_PPV_ARGS(m_commandSignature.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandSignature for occlusion culling (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            Finalize();
            return false;
        }
        m_stats = {};
        m_statsBuffer = CreateRawBuffer(device, kStatsCount, L"OcclusionStats", true);
        if (m_statsBuffer == nullptr) {
            Finalize();
            return false; // Error は GpuBuffer が出す
        }
        m_readback.Initialize(device);
        return true;
    }

    void OcclusionCulling::Finalize() {
        if (m_device != nullptr) {
            for (const GpuReadbackTicket& ticket : m_statsTickets) {
                m_readback.Discard(ticket);
            }
            m_readback.Finalize();
        }
        m_statsTickets.clear();
        m_statsFrame = 0;
        m_commands.reset();
        m_counts.reset();
        m_statsBuffer.reset();
        for (ViewState& view : m_views) {
            view = ViewState{};
        }
        m_slots.Clear();
        m_commandSignature.Reset();
        m_cullShader.reset();
        m_commandCapacity = 0;
        m_groupCapacity = 0;
        m_pipelineStates = nullptr;
        m_renderSystem = nullptr;
        m_device = nullptr;
    }

    OcclusionCulling::ViewState* OcclusionCulling::FindView(const RenderContext& context) {
        const auto index = static_cast<std::size_t>(context.m_viewFrame.m_id);
        return index < m_views.size() ? &m_views[index] : nullptr;
    }

    const OcclusionCulling::ViewState* OcclusionCulling::FindView(const RenderContext& context) const {
        const auto index = static_cast<std::size_t>(context.m_viewFrame.m_id);
        return index < m_views.size() ? &m_views[index] : nullptr;
    }

    void OcclusionCulling::PrepareFrame(const RenderFrame& frame) {
        if (m_device == nullptr || !m_renderSystem->IsOcclusionCullingEnabled()) {
            return;
        }
        // 候補と組の数は、不透明の列の要求の数を超えない。新しい枠も、1 フレームに要求の数より多くは増えない（視点の間で鍵は同じ枠）
        const std::size_t itemCount = frame.m_queue.GetOpaqueItems().size();
        if (itemCount == 0 || itemCount > std::numeric_limits<std::uint32_t>::max() / 4) {
            return;
        }
        const auto count = static_cast<std::uint32_t>(itemCount);
        EnsureBuffers(count, std::min(count, kMaxDispatchGroups));
        for (ViewState& view : m_views) {
            EnsureHistory(view, m_slots.GetSlotCount() + count);
        }
    }

    void OcclusionCulling::BeginView(RenderContext& context) {
        ViewState* const view = FindView(context);
        if (view == nullptr) {
            return;
        }
        view->m_groupItems.clear();
        view->m_groups.clear();
        view->m_candidates.clear();
        view->m_isUploaded = false;
        view->m_meshShaderHistory.reset();
        view->m_meshShaderEarlyOffset.reset();
        view->m_meshShaderRuns.clear();
        view->m_hasMeshShaderRuns = false;
        view->m_isActive = m_device != nullptr && m_renderSystem->IsOcclusionCullingEnabled();
#if ENGINE_DEBUG_TOOLS
        // カリングの視点を止めている間は、遮蔽で試さない（山は今のカメラの深度なので、止めた視点と合わない。DOD-2 の ⑫b。頂点シェーダーの道も MS の道も全部描く）
        if (context.m_viewFrame.m_meshletCullDebug != nullptr && context.m_viewFrame.m_meshletCullDebug->GetFrozenViewProjection()) {
            view->m_isActive = false;
        }
#endif
        if (!view->m_isActive) {
            view->m_hasFrame = false; // 入れ直したときは履歴を使わない
            return;
        }
        ++m_tick;
        if (m_tick % kCollectInterval == 0) {
            m_slots.Collect(m_tick);
        }
        if (context.m_viewFrame.m_id == RenderViewId::Main) {
            PollStats();
        }
        // 履歴が使えるか（決まり 2。初め、窓の大きさ・MSAA の数の変化、カメラの大きな動きでは使わない）
        const RenderView& renderView = context.GetView();
        const std::uint32_t sampleCount = context.GetTargetSampleCount();
        bool isValid = view->m_hasFrame && view->m_lastWidth == context.m_outputWidth && view->m_lastHeight == context.m_outputHeight && view->m_lastSampleCount == sampleCount;
        if (isValid) {
            const Matrix inverseLast = view->m_lastView.Inverse();
            const Vector3 lastPosition(inverseLast.Get(3, 0), inverseLast.Get(3, 1), inverseLast.Get(3, 2));
            const Vector3 moved = renderView.m_position - lastPosition;
            const float cosine = GetViewForward(view->m_lastView).Normalized().Dot(GetViewForward(renderView.m_view).Normalized());
            isValid = moved.Length() <= kOcclusionCameraJumpDistance && cosine >= kOcclusionCameraJumpCosine;
        }
        view->m_isHistoryValid = isValid;
        // MS の道の遮蔽（DOD-2 の ⑪）: 履歴が使える視点だけ、最後に作った山（このフレームの HiZPass の前なので、前のフレームまでの山）で 1 段目を試す
        if (isValid && m_hiZPass != nullptr) {
            if (const HiZFrame* const latest = m_hiZPass->FindLatestFrame(context); latest != nullptr) {
                view->m_meshShaderHistory = *latest;
            }
        }
        view->m_lastView = renderView.m_view;
        view->m_lastWidth = context.m_outputWidth;
        view->m_lastHeight = context.m_outputHeight;
        view->m_lastSampleCount = sampleCount;
        view->m_hasFrame = true;
    }

    bool OcclusionCulling::TryAddRun(const RenderContext& context, std::span<const RenderItem> run) {
        ViewState* const view = FindView(context);
        if (view == nullptr || !view->m_isActive || run.empty()) {
            return false;
        }
        const RenderItem& head = run.front();
        if (head.m_material == nullptr || head.m_mesh == nullptr || head.m_material->GetAlphaMode() != AlphaMode::Opaque) {
            return false; // 切り抜き（と混ぜる物）は載せない（P2）
        }
        const std::span<const SubMesh> subMeshes = head.m_mesh->GetSubMeshes();
        if (head.m_subMeshIndex >= subMeshes.size() || subMeshes[head.m_subMeshIndex].m_indexCount == 0) {
            return false;
        }
        const Shader* const shader = &head.m_material->GetShader();
        const std::array<const Shader*, 1> cullable = { shader };
        for (const RenderItem& item : run) {
            if (item.m_occlusionKey == 0 || !item.m_skinRows.empty() || item.m_morphOffsets != nullptr || item.m_isLodFadeSecondary || item.m_lodFade != 0.0f) {
                return false; // 鍵なし、スキン・モーフ、LOD の段の替わり目の帯の中は載せない（決まり 1）
            }
        }
        // PrepareFrame で作ったバッファに入りきらなければ受けない（フレームの中ではバッファを作れない）
        if (view->m_candidates.size() + run.size() > m_commandCapacity || view->m_groups.size() >= std::min(m_groupCapacity, kMaxDispatchGroups) ||
            m_slots.GetSlotCount() + run.size() > view->m_historyCapacity) {
            return false;
        }
        OcclusionGroupGpu group;
        group.m_candidateStart = static_cast<std::uint32_t>(view->m_candidates.size());
        group.m_commandStart = group.m_candidateStart; // 段の区画の中で、候補と同じ位置から詰める（数は候補の数を超えない）
        group.m_indexCount = subMeshes[head.m_subMeshIndex].m_indexCount;
        group.m_startIndex = subMeshes[head.m_subMeshIndex].m_startIndex;
        for (const RenderItem& item : run) {
            const BoundingSphere sphere = MakeItemBoundingSphere(item, cullable);
            if (!std::isfinite(sphere.m_radius)) {
                view->m_candidates.resize(group.m_candidateStart);
                return false;
            }
            const OcclusionSlotTable::Result slot = m_slots.FindOrAdd(item.m_occlusionKey, item.m_subMeshIndex, m_tick);
            OcclusionCandidateGpu candidate;
            candidate.m_objectIndex = item.m_objectIndex;
            candidate.m_slot = slot.m_slot;
            candidate.m_flags = slot.m_isNew ? kOcclusionCandidateFlagNew : 0u;
            candidate.m_sphere = { sphere.m_center.x, sphere.m_center.y, sphere.m_center.z, sphere.m_radius };
            view->m_candidates.push_back(candidate);
        }
        group.m_candidateCount = static_cast<std::uint32_t>(run.size());
        view->m_groups.push_back(group);
        view->m_groupItems.push_back(&head);
        return true;
    }

    bool OcclusionCulling::HasCandidates(const RenderContext& context) const {
        const ViewState* const view = FindView(context);
        return view != nullptr && view->m_isActive && (!view->m_groups.empty() || view->m_hasMeshShaderRuns);
    }

    HiZTestParamsGpu MakeHiZTestParamsGpu(const HiZTestParams* params) {
        HiZTestParamsGpu gpu;
        if (params == nullptr) {
            return gpu; // 段の数 0（試さない）
        }
        gpu.m_view = params->m_view;
        gpu.m_projection = { params->m_projectionScaleX, params->m_projectionScaleY, params->m_depthScale, params->m_depthOffset };
        gpu.m_screenWidth = static_cast<float>(params->m_screenWidth);
        gpu.m_screenHeight = static_cast<float>(params->m_screenHeight);
        gpu.m_nearZ = params->m_nearZ;
        gpu.m_mipCount = params->m_mipCount;
        return gpu;
    }

    std::optional<std::uint32_t> OcclusionCulling::AddMeshShaderRun(RenderContext& context, std::span<const RenderItem> run) {
        ViewState* const view = FindView(context);
        if (view == nullptr || !view->m_isActive || run.empty()) {
            return std::nullopt;
        }
        view->m_hasMeshShaderRuns = true; // 試さない組でも、次のフレームのために山を作る
        if (!view->m_meshShaderHistory) {
            return std::nullopt; // 前のフレームの山が無いか、履歴が使えない（全部描き、2 段目は何も起こさない）
        }
        if (!view->m_meshShaderEarlyOffset) {
            const HiZFrame& previous = *view->m_meshShaderHistory;
            // 山を AS が読む状態にする（途中の的の窓が、前のフレームの終わりに別の状態へ移していることがある）
            if (previous.m_pyramid != nullptr) {
                context.m_stateTracker.Transition(*previous.m_pyramid, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                context.m_stateTracker.Flush(context.m_commandList);
            }
            MeshletOcclusionGpu data;
            data.m_phase = kMeshletOcclusionPhaseEarly;
            data.m_previousPyramid = previous.m_srvIndex;
            data.m_previous = MakeHiZTestParamsGpu(&previous.m_params);
            const std::optional<UploadAllocation> allocation = context.m_device.GetUploadRing().TryAllocate(sizeof(MeshletOcclusionGpu), 16);
            if (!allocation) {
                view->m_meshShaderHistory.reset(); // リングが溢れた（Error は UploadRing が出す）。このフレームは試さない
                return std::nullopt;
            }
            std::memcpy(allocation->m_cpu, &data, sizeof(data));
            view->m_meshShaderEarlyOffset = static_cast<std::uint32_t>(allocation->m_offset);
        }
        view->m_meshShaderRuns.push_back(run);
        return view->m_meshShaderEarlyOffset;
    }

    void OcclusionCulling::RecordMeshShaderLate(RenderContext& context, RenderItemDrawer& drawer, ViewState& view, const HiZFrame* hiZ) {
        if (view.m_meshShaderRuns.empty() || !view.m_meshShaderHistory) {
            return;
        }
        const HiZFrame& previous = *view.m_meshShaderHistory;
        ResourceStateTracker& tracker = context.m_stateTracker;
        if (previous.m_pyramid != nullptr) {
            tracker.Transition(*previous.m_pyramid, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        if (hiZ != nullptr && hiZ->m_pyramid != nullptr) {
            tracker.Transition(*hiZ->m_pyramid, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        tracker.Flush(context.m_commandList);
        // 1 段目と同じ前のフレームの山で試し直し、隠れていた塊だけを今の山で試す（今の山が無ければ、隠れていた塊を全部描く）
        MeshletOcclusionGpu data;
        data.m_phase = kMeshletOcclusionPhaseLate;
        data.m_previousPyramid = previous.m_srvIndex;
        data.m_previous = MakeHiZTestParamsGpu(&previous.m_params);
        if (hiZ != nullptr) {
            data.m_currentPyramid = hiZ->m_srvIndex;
            data.m_current = MakeHiZTestParamsGpu(&hiZ->m_params);
        }
        const std::optional<UploadAllocation> allocation = context.m_device.GetUploadRing().TryAllocate(sizeof(MeshletOcclusionGpu), 16);
        if (!allocation) {
            return; // リングが溢れた（Error は UploadRing が出す）
        }
        std::memcpy(allocation->m_cpu, &data, sizeof(data));
        drawer.DrawMeshShaderRuns(context, view.m_meshShaderRuns, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, static_cast<std::uint32_t>(allocation->m_offset));
        view.m_meshShaderRuns.clear();
    }

    void OcclusionCulling::EnsureBuffers(std::uint32_t candidateCount, std::uint32_t groupCount) {
        if (candidateCount > m_commandCapacity || m_commands == nullptr) {
            const std::uint32_t capacity = RoundUpPowerOfTwo(candidateCount, kMinCommandCapacity);
            constexpr std::uint32_t kCommandWords = sizeof(OcclusionDrawCommand) / 4;
            m_commands = CreateRawBuffer(*m_device, capacity * kCommandWords * 2, L"OcclusionCommands", false);
            m_commandCapacity = m_commands != nullptr ? capacity : 0;
        }
        if (groupCount > m_groupCapacity || m_counts == nullptr) {
            const std::uint32_t capacity = RoundUpPowerOfTwo(groupCount, kMinGroupCapacity);
            m_counts = CreateRawBuffer(*m_device, capacity * 2, L"OcclusionCounts", false);
            m_groupCapacity = m_counts != nullptr ? capacity : 0;
        }
        // 作れなければ Error は GpuBuffer が出し、容量 0 のまま（TryAddRun が組を受けない）
    }

    void OcclusionCulling::EnsureHistory(ViewState& view, std::uint32_t slotCount) {
        if (view.m_history != nullptr && view.m_historyCapacity >= slotCount) {
            return;
        }
        const std::uint32_t capacity = RoundUpPowerOfTwo(slotCount, kMinHistoryCapacity);
        view.m_history = CreateRawBuffer(*m_device, capacity, L"OcclusionHistory", false);
        view.m_historyCapacity = view.m_history != nullptr ? capacity : 0;
        // 作り直した履歴は使わない。中身は 0 で埋めない（フレームの中で初めの写しを待たないため）。
        // 無効の間は 1 段目が全部の候補を描き、2 段目が全部の候補の履歴を書くので、前の中身は読まれない。
        view.m_hasFrame = false;
    }

    void OcclusionCulling::RecordPhase1(RenderContext& context, RenderItemDrawer& drawer) {
        ViewState* const view = FindView(context);
        if (view == nullptr || !view->m_isActive || view->m_groups.empty()) {
            return;
        }
        // バッファの大きさは TryAddRun が PrepareFrame で作った容量で確かめてある
        // 候補と組の表をリングに書く（2 段目も同じ所を読む）
        UploadRing& ring = context.m_device.GetUploadRing();
        const std::uint64_t candidateBytes = view->m_candidates.size() * sizeof(OcclusionCandidateGpu);
        const std::uint64_t groupBytes = view->m_groups.size() * sizeof(OcclusionGroupGpu);
        const std::optional<UploadAllocation> candidates = ring.TryAllocate(candidateBytes, 16);
        const std::optional<UploadAllocation> groups = candidates ? ring.TryAllocate(groupBytes, 16) : std::nullopt;
        if (!groups) {
            view->m_isActive = false;
            return; // リングが溢れた（Error は UploadRing が出す）
        }
        std::memcpy(candidates->m_cpu, view->m_candidates.data(), candidateBytes);
        std::memcpy(groups->m_cpu, view->m_groups.data(), groupBytes);
        view->m_candidateOffset = static_cast<std::uint32_t>(candidates->m_offset);
        view->m_groupOffset = static_cast<std::uint32_t>(groups->m_offset);
        view->m_isUploaded = true;
        // メインの視点の数え札を 0 にする（リングの 0 の区画から写す）
        if (context.m_viewFrame.m_id == RenderViewId::Main) {
            const std::optional<UploadAllocation> zeros = ring.TryAllocate(kStatsCount * 4, 16);
            if (zeros) {
                std::memset(zeros->m_cpu, 0, kStatsCount * 4);
                context.m_stateTracker.Transition(m_statsBuffer->GetTrackedResource(), D3D12_RESOURCE_STATE_COPY_DEST);
                context.m_stateTracker.Flush(context.m_commandList);
                context.m_commandList->CopyBufferRegion(m_statsBuffer->GetResource(), 0, ring.GetResource(), zeros->m_offset, kStatsCount * 4);
            }
        }
        RecordPhase(context, drawer, *view, 0, nullptr);
    }

    void OcclusionCulling::RecordPhase2(RenderContext& context, RenderItemDrawer& drawer, const HiZFrame* hiZ) {
        ViewState* const view = FindView(context);
        if (view == nullptr || !view->m_isActive) {
            return;
        }
        RecordMeshShaderLate(context, drawer, *view, hiZ);
        if (!view->m_isUploaded) {
            return;
        }
        RecordPhase(context, drawer, *view, 1, hiZ);
        ResourceStateTracker& tracker = context.m_stateTracker;
        if (context.m_viewFrame.m_id == RenderViewId::Main && m_statsFrame++ % kStatsReadbackInterval == 0 && m_statsTickets.size() < kMaxStatsTickets) {
            const GpuReadbackTicket ticket = m_readback.RecordCopy(context.m_commandList, tracker, *m_statsBuffer);
            if (ticket.IsValid()) {
                m_statsTickets.push_back(ticket);
            }
        }
        // GpuBuffer の状態の決まり（COMMON へ戻す。次の視点と次のフレームが、COMMON から移す）
        tracker.Transition(view->m_history->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        tracker.Transition(m_commands->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        tracker.Transition(m_counts->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        tracker.Transition(m_statsBuffer->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        tracker.Flush(context.m_commandList);
    }

    void OcclusionCulling::RecordPhase(RenderContext& context, RenderItemDrawer& drawer, ViewState& view, std::uint32_t phase, const HiZFrame* hiZ) {
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreateCompute(*m_cullShader);
        if (pipelineState == nullptr) {
            return; // Error は PipelineStateCache が出す
        }
        ResourceStateTracker& tracker = context.m_stateTracker;
        tracker.Transition(view.m_history->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        tracker.Transition(m_commands->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        tracker.Transition(m_counts->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        tracker.Transition(m_statsBuffer->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if (!context.BindComputePipeline(pipelineState)) {
            return;
        }
        const bool isMain = context.m_viewFrame.m_id == RenderViewId::Main;
        OcclusionCullCB constants;
        constants.g_occCandidateOffset = view.m_candidateOffset;
        constants.g_occGroupOffset = view.m_groupOffset;
        constants.g_occGroupCount = static_cast<std::uint32_t>(view.m_groups.size());
        constants.g_occPhase = phase;
        constants.g_occIsHistoryValid = view.m_isHistoryValid ? 1u : 0u;
        constants.g_occCommandBase = phase * m_commandCapacity;
        constants.g_occCountBase = phase * m_groupCapacity;
        constants.g_occCollectStats = isMain ? 1u : 0u;
        std::uint32_t hiZSrvIndex = 0;
        if (hiZ != nullptr) {
            constants.g_occHiZView = hiZ->m_params.m_view;
            constants.g_occHiZProjection = { hiZ->m_params.m_projectionScaleX, hiZ->m_params.m_projectionScaleY, hiZ->m_params.m_depthScale, hiZ->m_params.m_depthOffset };
            constants.g_occHiZScreenWidth = static_cast<float>(hiZ->m_params.m_screenWidth);
            constants.g_occHiZScreenHeight = static_cast<float>(hiZ->m_params.m_screenHeight);
            constants.g_occHiZNearZ = hiZ->m_params.m_nearZ;
            constants.g_occHiZMipCount = hiZ->m_params.m_mipCount;
            hiZSrvIndex = hiZ->m_srvIndex;
        }
        if (!context.SetComputeConstants(std::as_bytes(std::span<const OcclusionCullCB>(&constants, 1)))) {
            return; // リングが溢れた（Error は UploadRing が出す）
        }
        std::array<std::uint32_t, kIndexCount> indices{};
        indices[kSlotRing] = context.m_device.GetUploadRingSrvIndex();
        indices[kSlotHistory] = view.m_history->GetUavIndex();
        indices[kSlotCommands] = m_commands->GetUavIndex();
        indices[kSlotCounts] = m_counts->GetUavIndex();
        indices[kSlotStats] = m_statsBuffer->GetUavIndex();
        indices[kSlotHiZ] = hiZSrvIndex;
        context.SetComputeIndices(indices);
        context.DispatchCompute(constants.g_occGroupCount);
        // 命令と数を ExecuteIndirect が読む状態へ移し、組ごとに描く
        tracker.Transition(m_commands->GetTrackedResource(), D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        tracker.Transition(m_counts->GetTrackedResource(), D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        tracker.Flush(context.m_commandList);
        m_indirectDraws.clear();
        for (std::size_t index = 0; index < view.m_groups.size(); ++index) {
            const OcclusionGroupGpu& group = view.m_groups[index];
            RenderItemDrawer::IndirectDraw draw;
            draw.m_item = view.m_groupItems[index];
            draw.m_argumentOffset = (static_cast<std::uint64_t>(constants.g_occCommandBase) + group.m_commandStart) * sizeof(OcclusionDrawCommand);
            draw.m_maxCommandCount = group.m_candidateCount;
            draw.m_countOffset = (static_cast<std::uint64_t>(constants.g_occCountBase) + index) * 4;
            m_indirectDraws.push_back(draw);
        }
        drawer.DrawIndirect(context, m_indirectDraws, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, m_commandSignature.Get(), m_commands->GetResource(),
            m_counts->GetResource());
    }

    void OcclusionCulling::PollStats() {
        while (!m_statsTickets.empty()) {
            std::array<std::uint32_t, kStatsCount> values{};
            const GpuReadbackStatus status = m_readback.Poll(m_statsTickets.front(), std::as_writable_bytes(std::span(values)));
            if (status == GpuReadbackStatus::Pending) {
                return;
            }
            if (status == GpuReadbackStatus::Ready) {
                m_stats = OcclusionStats{ values[0], values[1], values[2], values[3] };
                m_renderSystem->ReportOcclusionStats(m_stats);
            }
            m_statsTickets.erase(m_statsTickets.begin());
        }
    }
} // namespace Engine
