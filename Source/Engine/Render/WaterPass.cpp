#include "Engine/Render/WaterPass.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <span>

#include <d3d12.h>

#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Render/AtmosphereTables.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/SceneTargetPass.h"
#include "Engine/Render/SkyPass.h"
#include "Engine/Render/WaterItem.h"
#include "Engine/Render/WaterfallItem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/ColorSpace.h"

namespace Engine {
    namespace {
        /// @brief 点のバッファと色の写しを読む状態（頂点と画素のシェーダーが読む）。
        constexpr D3D12_RESOURCE_STATES kSampleReadState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        constexpr std::array<const wchar_t*, 2> kCopyNames = { L"WaterSceneColorCopy", L"WaterSceneColorCopyEditor" };

        /// @brief 水面の値を MaterialCB の欄に詰める（WaterSurface.hlsli の先頭の並び）。
        /// @brief 画面の反射の辿る歩数と細かく詰める歩数（9e2w の c④。問 c4-1 の A: 内蔵の GPU は半分。Iris Xe で 16 + 4 歩は +1.45 ms だった）。
        constexpr std::uint32_t kReflectionSteps = 16;
        constexpr std::uint32_t kReflectionRefineSteps = 4;
        constexpr std::uint32_t kIntegratedReflectionSteps = 8;
        constexpr std::uint32_t kIntegratedReflectionRefineSteps = 2;

        [[nodiscard]] MaterialCB MakeWaterConstants(const WaterItem& item, std::uint32_t samplesIndex, std::uint32_t sceneColorIndex, std::uint32_t sceneDepthIndex, bool hasSky,
            bool isIntegratedGpu, std::uint32_t impactsIndex, std::uint32_t impactCount) {
            MaterialCB constants{};
            const Vector3 shallow = ToShaderColor(item.m_look.m_shallowColor);
            constants.g_baseColor = Vector4(shallow.x, shallow.y, shallow.z, item.m_look.m_clarity);
            constants.g_emissiveColor = ToShaderColor(item.m_look.m_deepColor);
            constants.g_metallic = item.m_look.m_reflectionStrength;
            constants.g_roughness = hasSky ? 1.0f : 0.0f;
            constants.g_normalScale = item.m_look.m_edgeBlendDepth;
            constants.g_custom[0] = Vector4(item.m_grid.m_origin.x, item.m_grid.m_origin.z, item.m_grid.m_cellSize, item.m_time);
            constants.g_custom[1] = Vector4(std::bit_cast<float>(item.m_grid.m_width), std::bit_cast<float>(item.m_grid.m_height), std::bit_cast<float>(samplesIndex),
                std::bit_cast<float>(sceneDepthIndex));
            constants.g_custom[2] = Vector4(item.m_look.m_waveStrength, item.m_look.m_waveScale, item.m_look.m_foamStrength, std::bit_cast<float>(sceneColorIndex));
            const std::uint32_t steps = isIntegratedGpu ? kIntegratedReflectionSteps : kReflectionSteps;
            const std::uint32_t refineSteps = isIntegratedGpu ? kIntegratedReflectionRefineSteps : kReflectionRefineSteps;
            constants.g_custom[3] = Vector4(std::bit_cast<float>(steps), std::bit_cast<float>(refineSteps), std::bit_cast<float>(impactsIndex), std::bit_cast<float>(impactCount));
            return constants;
        }

        /// @brief 滝の幕の値を MaterialCB の欄に詰める（Waterfall.hlsli の先頭の並び。9e2w の c⑤）。
        [[nodiscard]] MaterialCB MakeWaterfallConstants(const WaterfallItem& item, std::uint32_t sceneColorIndex, std::uint32_t sceneDepthIndex, bool hasSky) {
            const WaterfallShape& shape = item.m_shape;
            MaterialCB constants{};
            const Vector3 color = ToShaderColor(item.m_look.m_color);
            constants.g_baseColor = Vector4(color.x, color.y, color.z, shape.m_amount);
            constants.g_emissiveColor = shape.m_lipCenter;
            constants.g_metallic = shape.m_halfWidth;
            constants.g_roughness = hasSky ? 1.0f : 0.0f;
            constants.g_custom[0] = Vector4(shape.m_across.x, shape.m_across.z, shape.m_forward.x, shape.m_forward.z);
            constants.g_custom[1] = Vector4(shape.m_launchSpeed, shape.m_fallTime, shape.m_bottomSpread, shape.m_drop);
            constants.g_custom[2] = Vector4(item.m_time, item.m_look.m_streakScale, std::bit_cast<float>(sceneColorIndex), std::bit_cast<float>(sceneDepthIndex));
            constants.g_custom[3] = Vector4(item.m_look.m_density, 0.0f, 0.0f, 0.0f);
            return constants;
        }

        /// @brief 滝つぼの泡の広がる距離（m）: 落ちる時の幅と落差で広がる。
        constexpr float kImpactFoamBaseRadius = 0.6f;
        constexpr float kImpactFoamRadiusPerDrop = 0.12f;
        constexpr float kImpactFoamRadiusPerWidth = 0.25f;
    } // namespace

    std::vector<Vector4> WaterPass::MakeWaterfallImpacts(std::span<const WaterfallItem> waterfalls) {
        std::vector<Vector4> impacts;
        for (const WaterfallItem& item : waterfalls) {
            if (impacts.size() >= static_cast<std::size_t>(kMaxWaterfallImpacts) * 2 || !(item.m_look.m_foamStrength > 0.0f)) {
                continue;
            }
            const WaterfallShape& shape = item.m_shape;
            const Vector3 center = GetWaterfallImpactCenter(shape);
            const float halfWidth = GetWaterfallImpactHalfWidth(shape);
            const float radius = kImpactFoamBaseRadius + shape.m_drop * kImpactFoamRadiusPerDrop + halfWidth * kImpactFoamRadiusPerWidth;
            const float strength = item.m_look.m_foamStrength * (0.4f + 0.6f * shape.m_amount);
            impacts.emplace_back(center.x, center.y, center.z, halfWidth);
            impacts.emplace_back(shape.m_across.x, shape.m_across.z, radius, strength);
        }
        return impacts;
    }

    WaterPass::WaterPass(SceneTargetPass& sceneTargetPass) : m_sceneTargetPass(&sceneTargetPass) {}

    WaterPass::~WaterPass() { Finalize(); }

    bool WaterPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        m_shader = renderSystem.GetStandardShader(StandardShader::Water);
        m_multisampleShader = renderSystem.GetStandardShader(StandardShader::WaterMs);
        m_waterfallShader = renderSystem.GetStandardShader(StandardShader::Waterfall);
        m_waterfallMultisampleShader = renderSystem.GetStandardShader(StandardShader::WaterfallMs);
        if (m_shader == nullptr || m_multisampleShader == nullptr || m_waterfallShader == nullptr || m_waterfallMultisampleShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard water shader is not loaded.");
            Finalize();
            return false;
        }
        m_device = &device;
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_atmosphereTables = &renderSystem.GetAtmosphereTables();
        return true;
    }

    void WaterPass::Finalize() {
        m_sampleBuffers.clear();
        for (ViewCopy& copy : m_viewCopies) {
            copy.m_color.Destroy();
            copy.m_impacts.reset();
            copy.m_uploadedImpacts.clear();
        }
        m_impacts.clear();
        m_waterfallMultisampleShader.reset();
        m_waterfallShader.reset();
        m_pipelineStates = nullptr;
        m_atmosphereTables = nullptr;
        m_device = nullptr;
        m_multisampleShader.reset();
        m_shader.reset();
    }

    void WaterPass::OnResize(RenderViewId view, int width, int height) {
        const auto index = static_cast<std::size_t>(view);
        if (index >= m_viewCopies.size()) {
            return;
        }
        m_viewCopies[index].m_requestedWidth = width;
        m_viewCopies[index].m_requestedHeight = height;
    }

    void WaterPass::PrepareFrame(const RenderFrame& frame) {
        if (m_device == nullptr) {
            return;
        }
        const std::span<const WaterItem> items = frame.m_queue.GetWaterItems();
        for (auto& [id, buffer] : m_sampleBuffers) {
            buffer.m_isUsed = false;
        }
        for (const WaterItem& item : items) {
            if (item.m_gpuSamplesSrvIndex != 0 || item.m_samples == nullptr) {
                continue;
            }
            const auto count = static_cast<std::uint32_t>(item.m_samples->size());
            SampleBuffer& buffer = m_sampleBuffers[item.m_waterId];
            buffer.m_isUsed = true;
            if (count == 0 || (buffer.m_buffer != nullptr && buffer.m_count == count)) {
                continue;
            }
            // 点の数が変わったら作り直す（中身は、描く所で写す）。作れなければ、この水は描かない（Error は GpuBuffer が出す）
            GpuBufferDesc desc;
            desc.m_kind = GpuBufferKind::Structured;
            desc.m_elementSize = sizeof(WaterSample);
            desc.m_elementCount = count;
            desc.m_name = L"WaterSamples";
            buffer.m_buffer = GpuBuffer::Create(*m_device, desc);
            buffer.m_count = buffer.m_buffer != nullptr ? count : 0;
            buffer.m_uploadedRevision = 0;
        }
        // このフレームに積まれなかった水の点は手放す（GpuBuffer が遅延解放の列へ渡す）
        std::erase_if(m_sampleBuffers, [](const auto& entry) { return !entry.second.m_isUsed; });
        // 滝つぼの当たる線（9e2w の c⑤）
        const std::span<const WaterfallItem> waterfalls = frame.m_queue.GetWaterfallItems();
        m_impacts = MakeWaterfallImpacts(waterfalls);
        if (items.empty() && waterfalls.empty()) {
            return;
        }
        // 場面の色の写し（1 サンプルの場面で使う。大きさが変わったら作り直す。作れなければ、その視点では水を描かない）
        for (std::size_t index = 0; index < m_viewCopies.size(); ++index) {
            ViewCopy& copy = m_viewCopies[index];
            if (copy.m_requestedWidth <= 0 || copy.m_requestedHeight <= 0 || copy.m_hasFailed) {
                continue;
            }
            const RenderTargetDesc& desc = copy.m_color.GetDesc();
            if (copy.m_color.IsCreated() && static_cast<int>(desc.m_width) == copy.m_requestedWidth && static_cast<int>(desc.m_height) == copy.m_requestedHeight) {
                continue;
            }
            const RenderTargetDesc created{ static_cast<std::uint32_t>(copy.m_requestedWidth), static_cast<std::uint32_t>(copy.m_requestedHeight),
                RenderTargetColorFormat::Rgba16Float, RenderTargetDepthFormat::None };
            copy.m_hasFailed = !copy.m_color.Create(*m_device, created, kCopyNames[index]);
        }
        // 視点ごとの当たる線のバッファ（水面と滝の両方があるフレームに、初めて作る。作れなければ泡を足さない。Error は GpuBuffer が出す）
        if (!m_impacts.empty() && !items.empty()) {
            for (ViewCopy& copy : m_viewCopies) {
                if (copy.m_impacts != nullptr || copy.m_requestedWidth <= 0) {
                    continue;
                }
                GpuBufferDesc desc;
                desc.m_kind = GpuBufferKind::Structured;
                desc.m_elementSize = sizeof(Vector4);
                desc.m_elementCount = kMaxWaterfallImpacts * 2;
                desc.m_name = L"WaterfallImpacts";
                copy.m_impacts = GpuBuffer::Create(*m_device, desc);
                copy.m_uploadedImpacts.clear();
            }
        }
    }

    void WaterPass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_shader != nullptr, "WaterPass is not initialized.");
        const std::span<const WaterItem> items = context.m_frame.m_queue.GetWaterItems();
        const std::span<const WaterfallItem> waterfalls = context.m_frame.m_queue.GetWaterfallItems();
        if (items.empty() && waterfalls.empty()) {
            return;
        }
        RenderTarget* const sceneTarget = m_sceneTargetPass->FindActiveTarget(context);
        if (sceneTarget == nullptr) {
            return; // 場面の的に描かないフレームは、場面の色と深度を読めない
        }
        ENGINE_ASSERT(context.m_target == sceneTarget, "WaterPass must be drawn onto the scene target (register it after AtmospherePass and before TransparentPass).");
        const auto viewIndex = static_cast<std::size_t>(context.m_viewFrame.m_id);
        if (viewIndex >= m_viewCopies.size()) {
            return;
        }
        ViewCopy& copy = m_viewCopies[viewIndex];
        const bool isMultisample = sceneTarget->GetSampleCount() > 1;
        const RenderTargetDesc& targetDesc = sceneTarget->GetDesc();
        if (!copy.m_color.IsCreated() || copy.m_color.GetDesc().m_width != targetDesc.m_width || copy.m_color.GetDesc().m_height != targetDesc.m_height) {
            // 写しの大きさが合わないフレーム（次のフレームの前に作り直す）
            copy.m_requestedWidth = static_cast<int>(targetDesc.m_width);
            copy.m_requestedHeight = static_cast<int>(targetDesc.m_height);
            return;
        }
        // PSO（作れない鍵のフレームは、その物を描かない）。深度は置かず、シェーダーが場面の深度と比べる。両面を描く。水面は混ぜずに書き、滝の幕はアルファで混ぜる
        const auto findPipeline = [&](const Shader& shader, BlendStateType blend) {
            PipelineStateKey key{};
            key.m_shader = &shader;
            key.m_shaderVersion = shader.GetVersion();
            key.m_rasterizer = RasterizerStateType::CullNone;
            key.m_depthStencil = DepthStencilStateType::Disabled;
            key.m_blend = blend;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = sceneTarget->GetColorFormat();
            key.m_depthFormat = DXGI_FORMAT_UNKNOWN;
            key.m_sampleCount = sceneTarget->GetSampleCount();
            return m_pipelineStates->FindOrCreate(key); // Error は PipelineStateCache が鍵ごとに 1 回出す
        };
        ID3D12PipelineState* const pipelineState = items.empty() ? nullptr : findPipeline(isMultisample ? *m_multisampleShader : *m_shader, BlendStateType::Opaque);
        ID3D12PipelineState* const waterfallPipelineState =
            waterfalls.empty() ? nullptr : findPipeline(isMultisample ? *m_waterfallMultisampleShader : *m_waterfallShader, BlendStateType::AlphaBlend);
        if (pipelineState == nullptr && waterfallPipelineState == nullptr) {
            return;
        }
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        // 1. CPU の点を、変わったフレームだけ写す
        for (const WaterItem& item : items) {
            const auto found = m_sampleBuffers.find(item.m_waterId);
            if (item.m_gpuSamplesSrvIndex != 0 || found == m_sampleBuffers.end() || found->second.m_buffer == nullptr || item.m_samples == nullptr) {
                continue;
            }
            SampleBuffer& buffer = found->second;
            if (buffer.m_uploadedRevision != item.m_revision && item.m_samples->size() == buffer.m_count) {
                if (buffer.m_buffer->RecordWrite(*m_device, commandList, context.m_stateTracker, std::as_bytes(std::span(*item.m_samples)))) {
                    buffer.m_uploadedRevision = item.m_revision;
                }
            }
            context.m_stateTracker.Transition(buffer.m_buffer->GetTrackedResource(), kSampleReadState);
        }
        // 滝つぼの当たる線（変わったときだけ写す。写した後は COMMON のまま、水面の画素のシェーダーが読む）
        std::uint32_t impactsIndex = 0;
        std::uint32_t impactCount = 0;
        if (pipelineState != nullptr && copy.m_impacts != nullptr && !m_impacts.empty()) {
            bool isUploaded = copy.m_uploadedImpacts == m_impacts;
            if (!isUploaded && copy.m_impacts->RecordWrite(*m_device, commandList, context.m_stateTracker, std::as_bytes(std::span(m_impacts)))) {
                copy.m_uploadedImpacts = m_impacts;
                isUploaded = true;
            }
            if (isUploaded) {
                impactsIndex = copy.m_impacts->GetSrvIndex();
                impactCount = static_cast<std::uint32_t>(m_impacts.size() / 2);
            }
        }
        // 2. 場面の色の写し（1 サンプルなら CopyResource、多重サンプルなら ResolveSubresource で平均して、自分の写しへ。SceneTargetPass::ResolveColor は
        //    後処理の定数（b6）を読むので、場面の束のこの時点では使わない）
        context.m_stateTracker.Transition(sceneTarget->GetColor(), isMultisample ? D3D12_RESOURCE_STATE_RESOLVE_SOURCE : D3D12_RESOURCE_STATE_COPY_SOURCE);
        context.m_stateTracker.Transition(copy.m_color.GetColor(), isMultisample ? D3D12_RESOURCE_STATE_RESOLVE_DEST : D3D12_RESOURCE_STATE_COPY_DEST);
        context.m_stateTracker.Flush(commandList);
        if (isMultisample) {
            commandList->ResolveSubresource(copy.m_color.GetColor().m_resource.Get(), 0, sceneTarget->GetColor().m_resource.Get(), 0, sceneTarget->GetColorFormat());
        }
        else {
            commandList->CopyResource(copy.m_color.GetColor().m_resource.Get(), sceneTarget->GetColor().m_resource.Get());
        }
        context.m_stateTracker.Transition(copy.m_color.GetColor(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        const std::uint32_t sceneColorIndex = copy.m_color.GetColorSrvIndex();
        // 3. 空の値（反射。空の無いカメラは、環境光の色で反射する）
        const RenderView& view = context.GetView();
        const bool hasSky = view.m_sky.m_isEnabled;
        SkyCB skyConstants{};
        if (!TryMakeSkyInverseViewProjection(view, skyConstants.g_skyInverseViewProjection)) {
            context.BindTarget(*sceneTarget);
            return; // 投影が壊れたカメラでは描かない（深度から位置を戻せない）
        }
        if (hasSky) {
            MakeSkyEnvironmentConstants(view.m_sky, context.m_frame.m_light, skyConstants);
            m_atmosphereTables->ApplyToSkyConstants(view.m_sky, context.m_frame.m_light, skyConstants);
            ApplySkyCloudCameraOffset(view, skyConstants);
        }
        // 4. 深度を読む状態へ遷移させ、場面の的の色だけを描く先に置いて、水面ごとに描く
        context.m_stateTracker.Transition(sceneTarget->GetDepth(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindTargetColorOnly(*sceneTarget);
        if (!m_skyConstants.WriteAndBind(context.m_device.GetUploadRing(), commandList, kRootParameterSkyCB, skyConstants)) {
            context.BindTarget(*sceneTarget);
            return; // リングが溢れた（Error は UploadRing が出す）
        }
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        if (pipelineState != nullptr) {
            commandList->SetPipelineState(pipelineState);
        }
        for (const WaterItem& item : pipelineState != nullptr ? items : std::span<const WaterItem>()) {
            std::uint32_t samplesIndex = item.m_gpuSamplesSrvIndex;
            if (samplesIndex == 0) {
                const auto found = m_sampleBuffers.find(item.m_waterId);
                if (found == m_sampleBuffers.end() || found->second.m_buffer == nullptr || found->second.m_uploadedRevision == 0) {
                    continue; // 点をまだ写せていない
                }
                samplesIndex = found->second.m_buffer->GetSrvIndex();
            }
            const MaterialCB constants = MakeWaterConstants(item, samplesIndex, sceneColorIndex, sceneTarget->GetDepthSrvIndex(), hasSky,
                context.m_device.IsUnifiedMemoryArchitecture(), impactsIndex, impactCount);
            if (!m_materialConstants.WriteAndBind(context.m_device.GetUploadRing(), commandList, kRootParameterMaterialCB, constants)) {
                break;
            }
            const auto quadCount = static_cast<UINT>((item.m_grid.m_width - 1) * (item.m_grid.m_height - 1));
            commandList->DrawInstanced(quadCount * 6, 1, 0, 0);
        }
        // 滝の幕（9e2w の c⑤）: 水面の後に、2 層の帯（内蔵の GPU は 1 層）をアルファで混ぜる（後の層が前の層の上に混ざる。滝どうしの前後は並べない）
        if (waterfallPipelineState != nullptr) {
            commandList->SetPipelineState(waterfallPipelineState);
            for (const WaterfallItem& item : waterfalls) {
                const MaterialCB constants = MakeWaterfallConstants(item, sceneColorIndex, sceneTarget->GetDepthSrvIndex(), hasSky);
                if (!m_materialConstants.WriteAndBind(context.m_device.GetUploadRing(), commandList, kRootParameterMaterialCB, constants)) {
                    break;
                }
                commandList->DrawInstanced(kWaterfallVertexCount, context.m_device.IsUnifiedMemoryArchitecture() ? kIntegratedWaterfallLayerCount : kWaterfallLayerCount, 0, 0);
            }
        }
        // 5. 場面の的を深度ごと置き直す（深度は DEPTH_WRITE に戻る。後の透明の物が深度を比べる）
        context.BindTarget(*sceneTarget);
    }
} // namespace Engine
