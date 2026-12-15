#include "Engine/Render/PathTracePass.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <span>
#include <string>
#include <utility>

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/EnvironmentMap.h"
#include "Engine/Graphics/GpuMarkerScope.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/PathTraceConstants.h"
#include "Engine/Render/AtmosphereTables.h"
#include "Engine/Render/EnvironmentLighting.h"
#include "Engine/Render/PunctualLightCulling.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Render/SkyPass.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/ColorSpace.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"
#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

namespace Engine {
    namespace {
        constexpr UINT kParameterPathTrace = 0;      ///< b13 のパストレースの定数（ルート CBV。PathTraceCB）
        constexpr UINT kParameterSky = 1;            ///< b7 の空の値（ルート CBV。SkyCB。カメラのレイが外れたときの空の式。PT3。計画の問 T23）
        constexpr UINT kParameterCount = 2;
        constexpr UINT kPathTraceRegister = 13;      ///< PathTrace.hlsli の PathTraceBuffer の b の番号
        constexpr UINT kLinearWrapSamplerRegister = 0;  ///< Common.hlsli の g_LinearWrapSampler の s の番号（テクスチャ。PT1）
        constexpr UINT kLinearClampSamplerRegister = 1; ///< Common.hlsli の g_LinearClampSampler の s の番号（空の表と環境のキューブ。PT3）
        constexpr std::uint32_t kGroupSize = 8;      ///< PathTraceCS の [numthreads(8, 8, 1)]（PATH_TRACE_GROUP_SIZE）
        constexpr UINT kFullScreenVertexCount = 3;   ///< 全画面の三角形の頂点の数（FullScreenVS が SV_VertexID 0〜2 から作る）
        constexpr std::uint32_t kAccumulationStride = 16; ///< 蓄積の 1 画素（float4）のバイト数
        constexpr std::uint32_t kEnvironmentTableGroupSize = 64; ///< PathTraceEnvironmentTableCS の [numthreads(64, 1, 1)]（PATH_TRACE_ENVIRONMENT_TABLE_GROUP_SIZE）
        constexpr std::uint32_t kEnvironmentTableRowCount = EnvironmentMap::kFaceCount * EnvironmentMap::kCubeSize; ///< 累積和の行の数（段 0 の線の数）
        constexpr std::uint32_t kEnvironmentTableCubeSlot = 0;  ///< 累積和の計算シェーダーの資源の番号: 環境のキューブの TEXTURE2DARRAY の SRV
        constexpr std::uint32_t kEnvironmentTableOutputSlot = 1; ///< 同じく、表の UAV
        static_assert(PathTracePass::kEnvironmentTableCount == kEnvironmentTableRowCount * EnvironmentMap::kCubeSize + kEnvironmentTableRowCount + 1,
            "PathTraceEnvironment.hlsli's table layout (PATH_TRACE_ENVIRONMENT_SIZE = 64, 6 faces) must be updated together.");

        /// @brief 環境の累積和の計算シェーダーの定数（PathTraceEnvironmentTableCS.hlsl の PathTraceEnvironmentTableBuffer（b11）と同じ並び。PT4）。
        struct PathTraceEnvironmentTableCB {
            std::uint32_t g_pteStage = 0; ///< 0 は行、1 は周辺
            std::array<std::uint32_t, 3> g_ptePad{};
        };
        static_assert(sizeof(PathTraceEnvironmentTableCB) == 16, "PathTraceEnvironmentTableCS.hlsl's PathTraceEnvironmentTableBuffer must be updated together.");

        /// @brief 2 つの指紋がバイトまで同じか（行列の値の比べ。NaN の行列も、同じバイトなら同じとみなす）。
        [[nodiscard]] bool IsSameFingerprint(const auto& a, const auto& b) {
            return std::memcmp(&a.m_view, &b.m_view, sizeof(a.m_view)) == 0 && std::memcmp(&a.m_projection, &b.m_projection, sizeof(a.m_projection)) == 0 &&
                a.m_width == b.m_width && a.m_height == b.m_height && a.m_scene == b.m_scene && a.m_background == b.m_background &&
                a.m_lights == b.m_lights && a.m_environment == b.m_environment;
        }
    } // namespace

    PathTracePass::~PathTracePass() { Finalize(); }

    bool PathTracePass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        m_device = &device;
        m_renderSystem = &renderSystem;
        m_views[static_cast<std::size_t>(RenderViewId::Main)].m_width = renderSystem.GetOutputWidth();
        m_views[static_cast<std::size_t>(RenderViewId::Main)].m_height = renderSystem.GetOutputHeight();
        renderSystem.AttachPathTracePass(this);
        // RayQuery（DXR 1.1）の無い GPU では、何も作らない（「表示」に項目を出さない。PSO も作らないので、Warn も増えない。FW12-GPU-008）
        if (!device.IsRayQuerySupported()) {
            return true;
        }
        m_resolveShader = renderSystem.GetStandardShader(StandardShader::PathTraceResolve);
        m_energyTable = BuildPathTraceEnergyTable(); // エネルギーの表（決まった値。PT3）
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        if (m_resolveShader == nullptr || !CreateRootSignature() || !CreatePipelineState(renderSystem.GetShaderDirectory())) {
            Finalize(); // 作った物を片付ける（CPP-ERR-003）
            return false;
        }
        // 環境の累積和（PT4）。作れなければ（Error は読み込みと GpuBuffer が出す）、環境は BSDF のレイだけで数える（絵の期待値は変わらない）
        m_environmentTableShader = renderSystem.LoadEngineComputeShader("PathTraceEnvironmentTableCS");
        GpuBufferDesc tableDesc;
        tableDesc.m_kind = GpuBufferKind::Structured;
        tableDesc.m_elementSize = sizeof(float);
        tableDesc.m_elementCount = kEnvironmentTableCount;
        tableDesc.m_isUnorderedAccess = true;
        tableDesc.m_name = L"PathTraceEnvironmentTable";
        m_environmentTable = m_environmentTableShader != nullptr ? GpuBuffer::Create(device, tableDesc) : nullptr;
        if (m_environmentTable == nullptr) {
            m_environmentTableShader.reset();
        }
        return true;
    }

    void PathTracePass::Finalize() {
        if (m_device == nullptr) {
            return;
        }
        for (std::size_t view = 0; view < m_views.size(); ++view) {
            ReleaseViewResources(static_cast<RenderViewId>(view));
        }
        m_environmentTable.reset(); // 資源と枡は遅延解放の列へ（GpuBuffer の決まり）
        m_environmentTableShader.reset();
        m_environmentTableBuildCount.reset();
        if (m_readbackBuffer != nullptr) {
            m_device->ReleaseLater(std::move(m_readbackBuffer));
        }
        if (m_pipelineState != nullptr) {
            m_device->ReleaseLater(std::move(m_pipelineState));
        }
        if (m_rootSignature != nullptr) {
            m_device->ReleaseLater(std::move(m_rootSignature));
        }
        if (m_renderSystem != nullptr && m_renderSystem->GetPathTracePass() == this) {
            m_renderSystem->AttachPathTracePass(nullptr);
        }
        m_resolveShader.reset();
        m_pipelineStates = nullptr;
        m_renderSystem = nullptr;
        m_device = nullptr;
        m_activeView.reset();
        m_fingerprint.reset();
        m_sampleCount = 0;
        m_isReadbackRecorded = false;
    }

    void PathTracePass::SetTargetSampleCount(std::uint32_t count) { m_targetSampleCount = std::clamp(count, 1u, kMaxTargetSampleCount); }

    void PathTracePass::SetMaxBounceCount(std::uint32_t count) {
        const std::uint32_t clamped = std::clamp(count, 1u, kMaxMaxBounceCount);
        if (clamped != m_maxBounceCount) {
            m_maxBounceCount = clamped;
            m_isResetRequested = true;
        }
    }

    void PathTracePass::SetEnvironmentSampling(PathTraceEnvironmentSampling sampling) {
        if (sampling >= PathTraceEnvironmentSampling::Count || sampling == m_environmentSampling) {
            return;
        }
        m_environmentSampling = sampling;
        m_isResetRequested = true;
    }

    void PathTracePass::PrepareFrame(const RenderFrame& frame) {
        if (!IsAvailable()) {
            return;
        }
        // パストレースの視点の蓄積と的だけを持つ（ほかの視点の物は手放す。1 フレームに 1 つの視点だけ。フレームの外なので、作ってよい）
        const std::optional<RenderViewId> view = m_renderSystem->GetPathTracedView();
        for (std::size_t index = 0; index < m_views.size(); ++index) {
            if (!view || static_cast<std::size_t>(*view) != index) {
                ReleaseViewResources(static_cast<RenderViewId>(index));
            }
        }
        if (view != m_activeView) {
            m_activeView = view;
            m_isResetRequested = true; // 描き方を選び直した
        }
        if (!view) {
            return;
        }
        bool isRecreated = false;
        const bool isReady = EnsureViewResources(*view, isRecreated);
        if (!isReady && !m_hasWarnedResourceFailure) {
            const ViewResources& resources = m_views[static_cast<std::size_t>(*view)];
            ENGINE_LOG_WARN(std::format("The path tracing buffers ({} view, {} x {}) cannot be created; the view shows the cleared scene target until they can be.",
                GetRenderViewName(*view), resources.m_width, resources.m_height));
        }
        m_hasWarnedResourceFailure = !isReady;
        if (isRecreated) {
            m_isResetRequested = true; // 中身の決まっていない蓄積から始める
        }
        BuildLights(frame);
    }

    void PathTracePass::BuildLights(const RenderFrame& frame) {
        // 太陽（ラスターの FrameCB の g_lightDirection・g_lightColor と同じ元。光に正対した面の照度にするので × π。計画の問 T17）
        m_sunToLight = -frame.m_light.m_direction.Normalized();
        m_sunIrradiance = Vector3(frame.m_light.m_color.x, frame.m_light.m_color.y, frame.m_light.m_color.z) * Math::kPi;
        // 点とスポット: 視点で絞らず、薄めない（fade 1）。使えない値の光だけ外す（計画の問 T19）
        m_lightRecords.clear();
        for (const PunctualLightData& light : frame.m_punctualLights) {
            if (!IsPunctualLightUsable(light)) {
                continue;
            }
            PunctualLightRecord record = MakePunctualLightRecord(light, 1.0f);
            record.m_colorAndSpotCosOuter.x *= Math::kPi;
            record.m_colorAndSpotCosOuter.y *= Math::kPi;
            record.m_colorAndSpotCosOuter.z *= Math::kPi;
            m_lightRecords.push_back(record);
        }
        // 別名の表（PT4。計画の問 T31）。光の表から決まるので、指紋には足さない
        m_lightWeights.clear();
        for (const PunctualLightRecord& record : m_lightRecords) {
            m_lightWeights.push_back(ComputePathTraceLightWeight(record));
        }
        m_lightAliases = BuildPathTraceLightAliasTable(m_lightWeights);
        std::uint64_t hash = MixPathTraceFingerprint(kPathTraceFingerprintSeed, &m_sunToLight, sizeof(m_sunToLight));
        hash = MixPathTraceFingerprint(hash, &m_sunIrradiance, sizeof(m_sunIrradiance));
        m_lightFingerprint = MixPathTraceFingerprint(hash, m_lightRecords.data(), m_lightRecords.size() * sizeof(PunctualLightRecord));
    }

    void PathTracePass::Draw(RenderContext& context) {
        if (!context.m_viewFrame.m_isPathTraced || !IsAvailable()) {
            return;
        }
        if (context.m_viewFrame.m_shouldCapturePathTrace) {
            m_isReadbackRecorded = false; // 前の撮る頼みの写しを、このフレームで写せなかったときに読み戻さない
        }
        ViewResources& resources = m_views[static_cast<std::size_t>(context.m_viewFrame.m_id)];
        if (resources.m_accumulation == nullptr || !resources.m_average.IsCreated()) {
            return; // 作れなかった（Warn は PrepareFrame が出す）。この視点は、消した場面の的のまま
        }
        const auto width = static_cast<std::uint32_t>(resources.m_width);
        const auto height = static_cast<std::uint32_t>(resources.m_height);
        const RenderView& view = context.GetView();
        // 場面の表（材質の表と指紋。PT1）と TLAS が無いフレーム（作れなかった）は、サンプルを足さずに前の平均のまま
        const std::optional<PathTraceSceneTables>& sceneTables = m_renderSystem->GetPathTraceSceneTables();
        const bool hasScene = sceneTables.has_value() && context.m_sceneAccelerationStructureSrvIndex.has_value() && context.m_raytracingGeometryTableSrvIndex.has_value();
        // 空の値（SkyPass と同じ口で作る。空が off の視点や逆行列の無いカメラは 0 のまま置き、シェーダーは読まない。PT3）と、環境の光（RenderSystem がこのフレームに
        // 決めた強さと、作った回数。PT3）
        SkyCB skyConstants{};
        Matrix skyInverseViewProjection;
        const bool isSkyEnabled = view.m_sky.m_isEnabled && TryMakeSkyInverseViewProjection(view, skyInverseViewProjection);
        if (isSkyEnabled) {
            skyConstants.g_skyInverseViewProjection = skyInverseViewProjection;
            MakeSkyEnvironmentConstants(view.m_sky, context.m_frame.m_light, skyConstants);
            m_renderSystem->GetAtmosphereTables().ApplyToSkyConstants(view.m_sky, context.m_frame.m_light, skyConstants);
            ApplySkyCloudCameraOffset(view, skyConstants); // 雲の層の模様を、空のパスと同じく地面に止める（SkyPass・WaterPass と同じ）
        }
        const float environmentIntensity = m_renderSystem->GetFrameEnvironmentIntensity();
        const EnvironmentLighting& environment = m_renderSystem->GetEnvironmentLighting();
        const std::uint64_t environmentBuildCount = environment.GetBuildCount();
        const std::array<float, 4> ambient{ context.m_frame.m_light.m_ambientColor.x, context.m_frame.m_light.m_ambientColor.y, context.m_frame.m_light.m_ambientColor.z, 0.0f };
        std::uint64_t environmentHash = MixPathTraceFingerprint(kPathTraceFingerprintSeed, &skyConstants, sizeof(skyConstants));
        environmentHash = MixPathTraceFingerprint(environmentHash, &environmentIntensity, sizeof(environmentIntensity));
        environmentHash = MixPathTraceFingerprint(environmentHash, &environmentBuildCount, sizeof(environmentBuildCount));
        environmentHash = MixPathTraceFingerprint(environmentHash, ambient.data(), sizeof(ambient));
        environmentHash = MixPathTraceFingerprint(environmentHash, &m_environmentSampling, sizeof(m_environmentSampling)); // 環境の引き方（PT4）
        // カメラか大きさか場面か外れたレイの色（消す色）か光（太陽と光の表。PT2）か空と環境（PT3）が変わったらやり直す（露出とトーンマップは平均の後に掛かるので、
        // 指紋に入れない）
        const Fingerprint fingerprint{ view.m_view, view.m_projection, width, height, hasScene ? sceneTables->m_fingerprint : (m_fingerprint ? m_fingerprint->m_scene : 0),
            view.m_clearColor, m_lightFingerprint, environmentHash };
        if (!m_fingerprint || !IsSameFingerprint(*m_fingerprint, fingerprint)) {
            m_isResetRequested = true;
        }
        if (m_isResetRequested) {
            Reset();
            m_fingerprint = fingerprint;
        }
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        ResourceStateTracker& tracker = context.m_stateTracker;
        TrackedResource& accumulation = resources.m_accumulation->GetTrackedResource();
        UploadRing& ring = context.m_device.GetUploadRing();
        // 1 サンプルを足す（目標に届いたら止める。GPU を休ませる）
        if (m_sampleCount < m_targetSampleCount && hasScene) {
            // 環境の累積和（環境の光が on で、キューブが作り直されたフレームだけ作る。PT4）
            const bool usesEnvironment = environment.IsBuilt() && environmentIntensity > 0.0f;
            const bool hasEnvironmentTable = usesEnvironment && UpdateEnvironmentTable(context, environmentBuildCount);
            const GpuMarkerScope marker(context.m_device, commandList, L"PathTraceSample");
            bool isInvertible = false;
            const Matrix inverseView = view.m_view.Inverse(&isInvertible);
            bool isProjectionInvertible = false;
            const Matrix inverseProjection = view.m_projection.Inverse(&isProjectionInvertible);
            const std::optional<UploadAllocation> allocation = isInvertible && isProjectionInvertible ? ring.TryAllocate(sizeof(PathTraceCB)) : std::nullopt;
            // 光の表（PT2。光が 0 個なら置かない。シェーダーは数が 0 なら読まない）。リングの生の SRV からバイトの位置で読む
            const std::size_t lightBytes = m_lightRecords.size() * sizeof(PunctualLightRecord);
            const std::optional<UploadAllocation> lightAllocation = allocation && lightBytes > 0 ? ring.TryAllocate(lightBytes) : std::nullopt;
            // 別名の表（PT4。光の表と同じ数）
            const std::size_t aliasBytes = m_lightAliases.size() * sizeof(PathTraceLightAlias);
            const std::optional<UploadAllocation> aliasAllocation = lightAllocation ? ring.TryAllocate(aliasBytes) : std::nullopt;
            // エネルギーの表と空の値（PT3）
            const std::optional<UploadAllocation> energyAllocation = allocation ? ring.TryAllocate(PathTraceEnergyTable::kByteSize) : std::nullopt;
            const std::optional<UploadAllocation> skyAllocation = energyAllocation ? ring.TryAllocate(sizeof(SkyCB)) : std::nullopt;
            if (allocation && (lightBytes == 0 || aliasAllocation) && skyAllocation) {
                PathTraceCB constants;
                constants.g_ptInverseView = inverseView;
                constants.g_ptInverseProjection = inverseProjection;
                constants.g_ptWidth = width;
                constants.g_ptHeight = height;
                constants.g_ptSampleIndex = m_sampleCount;
                constants.g_ptAccumulationUavIndex = resources.m_accumulation->GetUavIndex();
                constants.g_ptSceneIndex = *context.m_sceneAccelerationStructureSrvIndex;
                constants.g_ptGeometryTableIndex = *context.m_raytracingGeometryTableSrvIndex;
                constants.g_ptUploadRingIndex = context.m_device.GetUploadRingSrvIndex();
                constants.g_ptMaterialTableOffset = sceneTables->m_materialTableOffset;
                constants.g_ptMaterialCount = sceneTables->m_materialCount;
                constants.g_ptWetnessTableOffset = sceneTables->m_wetnessTableOffset; // 幾何ごとの濡れの表（濡れの仕組みの wt5）
                constants.g_ptWetnessCount = sceneTables->m_wetnessCount;
                constants.g_ptOutput = static_cast<std::uint32_t>(m_output);
                const std::array<float, 4> background = ToShaderColor(view.m_clearColor);
                constants.g_ptBackground = Vector3(background[0], background[1], background[2]);
                constants.g_ptSunToLight = m_sunToLight;
                constants.g_ptSunIrradiance = m_sunIrradiance;
                constants.g_ptSkyEnabled = isSkyEnabled ? 1u : 0u;
                constants.g_ptMaxBounceCount = m_maxBounceCount;
                constants.g_ptAmbientColor = Vector3(ambient[0], ambient[1], ambient[2]);
                constants.g_ptEnvironmentIntensity = environment.IsBuilt() ? environmentIntensity : 0.0f;
                constants.g_ptEnvironmentMapIndex = environment.GetMap().GetCubeSrvIndex();
                constants.g_ptEnvironmentSampling = static_cast<std::uint32_t>(m_environmentSampling);
                constants.g_ptEnvironmentTableEnabled = hasEnvironmentTable && constants.g_ptEnvironmentIntensity > 0.0f ? 1u : 0u;
                constants.g_ptEnvironmentTableIndex = m_environmentTable != nullptr ? m_environmentTable->GetSrvIndex() : 0u;
                std::memcpy(energyAllocation->m_cpu, m_energyTable.m_directional.data(), sizeof(m_energyTable.m_directional));
                std::memcpy(static_cast<std::byte*>(energyAllocation->m_cpu) + sizeof(m_energyTable.m_directional), m_energyTable.m_average.data(), sizeof(m_energyTable.m_average));
                constants.g_ptEnergyTableOffset = context.m_device.GetUploadRingByteOffset(energyAllocation->m_gpu);
                std::memcpy(skyAllocation->m_cpu, &skyConstants, sizeof(skyConstants));
                if (lightAllocation) {
                    std::memcpy(lightAllocation->m_cpu, m_lightRecords.data(), lightBytes);
                    constants.g_ptLightCount = static_cast<std::uint32_t>(m_lightRecords.size());
                    constants.g_ptLightTableOffset = context.m_device.GetUploadRingByteOffset(lightAllocation->m_gpu);
                    std::memcpy(aliasAllocation->m_cpu, m_lightAliases.data(), aliasBytes);
                    constants.g_ptLightAliasOffset = context.m_device.GetUploadRingByteOffset(aliasAllocation->m_gpu);
                }
                std::memcpy(allocation->m_cpu, &constants, sizeof(constants));
                tracker.Transition(accumulation, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                // 環境のキューブは、作った後は両方の読み（FW12-GPU-005）だが、Debug の途中の的の窓（DebugTargetViewPass）が画素の読みだけに置き直すことがあるので、
                // 読む前に戻す（PT3。両方の読みのままなら、遷移は積まれない）
                if (constants.g_ptEnvironmentIntensity > 0.0f) {
                    tracker.Transition(m_renderSystem->GetEnvironmentLightingForPathTrace().GetMap().GetCube(),
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                }
                // 環境の累積和（UAV で書いた後なら、遷移のバリアが書き終わりの待ちも兼ねる。PT4）
                if (constants.g_ptEnvironmentTableEnabled != 0u) {
                    tracker.Transition(m_environmentTable->GetTrackedResource(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                }
                tracker.Flush(commandList);
                // 計算のルートシグネチャは描画の物と別の欄なので、置いても描画の結び付けは崩れない
                commandList->SetComputeRootSignature(m_rootSignature.Get());
                commandList->SetPipelineState(m_pipelineState.Get());
                commandList->SetComputeRootConstantBufferView(kParameterPathTrace, allocation->m_gpu);
                commandList->SetComputeRootConstantBufferView(kParameterSky, skyAllocation->m_gpu);
                commandList->Dispatch((width + kGroupSize - 1) / kGroupSize, (height + kGroupSize - 1) / kGroupSize, 1);
                ++m_sampleCount;
                m_elapsedSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_resetTime).count();
            }
            if (m_environmentTable != nullptr) {
                tracker.Transition(m_environmentTable->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON); // 区切りの外では COMMON（遷移は、描く先を置くときに出す。PT4）
            }
            // 足せなかったフレーム（リングが溢れた。Error は UploadRing が出す。逆行列が無いカメラ）は、前の平均のまま
        }
        if (m_sampleCount == 0) {
            return; // まだ 1 サンプルも無い（中身が決まっていない）。この視点は、消した場面の的のまま
        }
        // 平均を的に書く（描画のルートシグネチャの b6 を借りる。PostEffectPass は、自分の定数を置き直す）
        const std::optional<UploadAllocation> resolveAllocation = ring.TryAllocate(sizeof(PathTraceResolveCB));
        if (!resolveAllocation) {
            tracker.Transition(accumulation, D3D12_RESOURCE_STATE_COMMON);
            tracker.Flush(commandList);
            return; // リングが溢れた（Error は UploadRing が出す）
        }
        PathTraceResolveCB resolveConstants;
        resolveConstants.g_ptResolveAccumulationIndex = resources.m_accumulation->GetSrvIndex();
        resolveConstants.g_ptResolveWidth = width;
        std::memcpy(resolveAllocation->m_cpu, &resolveConstants, sizeof(resolveConstants));
        RenderTarget* const previousTarget = context.m_target;
        bool isResolved = false;
        {
            const GpuMarkerScope marker(context.m_device, commandList, L"PathTraceResolve");
            // 書き終わりを待つ遷移（UAV → 読む状態）は、BindTarget が平均の的の遷移と一緒に出す
            tracker.Transition(accumulation, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            context.BindTarget(resources.m_average);
            PipelineStateKey key{};
            key.m_shader = m_resolveShader.get();
            key.m_shaderVersion = m_resolveShader->GetVersion();
            key.m_rasterizer = RasterizerStateType::CullBack; // 全画面の三角形は画面の上で時計回り（表）
            key.m_depthStencil = DepthStencilStateType::ReadOnly;
            key.m_blend = BlendStateType::Opaque;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = context.GetTargetColorFormat();
            key.m_depthFormat = context.GetTargetDepthFormat();
            key.m_sampleCount = context.GetTargetSampleCount();
            if (ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key); pipelineState != nullptr) {
                commandList->SetGraphicsRootConstantBufferView(kRootParameterPostEffectCB, resolveAllocation->m_gpu);
                commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                commandList->SetPipelineState(pipelineState);
                commandList->DrawInstanced(kFullScreenVertexCount, 1, 0, 0);
                isResolved = true;
            }
            // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）なら、差し替えない（平均の的の中身が決まっていない。この視点は、消した場面の的のまま）
        }
        // 撮る頼み（F9）のフレームは、蓄積を読み戻しのバッファへ写す
        if (context.m_viewFrame.m_shouldCapturePathTrace) {
            RecordReadback(context, resources);
        }
        // 蓄積は、区切りの外では COMMON に置く（GpuBuffer の状態の決まり）。遷移は、描く先を戻すときに出す
        tracker.Transition(accumulation, D3D12_RESOURCE_STATE_COMMON);
        if (previousTarget != nullptr) {
            context.BindTarget(*previousTarget);
        }
        else {
            context.BindBackBuffer();
        }
        if (isResolved) {
            context.m_sceneColorOverride = &resources.m_average;
        }
    }

    bool PathTracePass::UpdateEnvironmentTable(RenderContext& context, std::uint64_t environmentBuildCount) {
        if (m_environmentTable == nullptr || m_environmentTableShader == nullptr) {
            return false;
        }
        if (m_environmentTableBuildCount == environmentBuildCount) {
            return true;
        }
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreateCompute(*m_environmentTableShader);
        if (pipelineState == nullptr || !context.BindComputePipeline(pipelineState)) {
            return false; // PSO を作れなかった Error は PipelineStateCache が出す
        }
        const GpuMarkerScope marker(context.m_device, context.m_commandList, L"PathTraceEnvironmentTable");
        ResourceStateTracker& tracker = context.m_stateTracker;
        TrackedResource& table = m_environmentTable->GetTrackedResource();
        // キューブは作った後は両方の読み（FW12-GPU-005）。Debug の途中の的の窓が画素の読みだけに置き直すことがあるので、読む前に戻す
        tracker.Transition(m_renderSystem->GetEnvironmentLightingForPathTrace().GetMap().GetCube(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        tracker.Transition(table, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        std::array<std::uint32_t, 2> indices{};
        indices[kEnvironmentTableCubeSlot] = m_renderSystem->GetEnvironmentLighting().GetMap().GetCubeArraySrvIndex();
        indices[kEnvironmentTableOutputSlot] = m_environmentTable->GetUavIndex();
        // 段 0: 行ごとの累積和
        PathTraceEnvironmentTableCB constants;
        if (!context.SetComputeConstants(std::as_bytes(std::span<const PathTraceEnvironmentTableCB>(&constants, 1)))) {
            return false;
        }
        context.SetComputeIndices(indices);
        context.DispatchCompute((kEnvironmentTableRowCount + kEnvironmentTableGroupSize - 1) / kEnvironmentTableGroupSize);
        // 段 1: 周辺の累積和（段 0 の書き終わりを待つ）
        tracker.UnorderedAccessBarrier(table);
        constants.g_pteStage = 1;
        if (!context.SetComputeConstants(std::as_bytes(std::span<const PathTraceEnvironmentTableCB>(&constants, 1)))) {
            return false;
        }
        context.SetComputeIndices(indices);
        context.DispatchCompute(1);
        m_environmentTableBuildCount = environmentBuildCount;
        return true;
    }

    void PathTracePass::SetOutput(PathTraceOutput output) {
        if (output >= PathTraceOutput::Count || output == m_output) {
            return;
        }
        m_output = output;
        m_isResetRequested = true;
    }

    void PathTracePass::OnResize(RenderViewId view, int width, int height) {
        if (view >= RenderViewId::Count) {
            return;
        }
        // 大きさだけ覚える（作り直しは PrepareFrame で、パストレースの視点の物だけ）
        ViewResources& resources = m_views[static_cast<std::size_t>(view)];
        resources.m_width = width;
        resources.m_height = height;
    }

    std::optional<HdrImageData> PathTracePass::TryTakeReadback() {
        if (!m_isReadbackRecorded || m_readbackBuffer == nullptr) {
            return std::nullopt;
        }
        m_isReadbackRecorded = false;
        void* mapped = nullptr;
        const D3D12_RANGE readRange{ 0, static_cast<SIZE_T>(m_readbackBytes) };
        const HRESULT result = m_readbackBuffer->Map(0, &readRange, &mapped);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Resource::Map for the path tracing readback (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return std::nullopt;
        }
        HdrImageData image;
        image.m_width = m_readbackWidth;
        image.m_height = m_readbackHeight;
        const std::size_t pixelCount = static_cast<std::size_t>(m_readbackWidth) * m_readbackHeight;
        image.m_pixels.resize(pixelCount * 3);
        const auto* const sums = static_cast<const float*>(mapped);
        for (std::size_t pixel = 0; pixel < pixelCount; ++pixel) {
            const float count = sums[pixel * 4 + 3];
            const float scale = count > 0.0f ? 1.0f / count : 0.0f;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                image.m_pixels[pixel * 3 + channel] = sums[pixel * 4 + channel] * scale;
            }
        }
        const D3D12_RANGE writtenRange{ 0, 0 };
        m_readbackBuffer->Unmap(0, &writtenRange);
        return image;
    }

    bool PathTracePass::CreateRootSignature() {
        // ルート CBV 2 本（b13 のパストレースの定数と、b7 の空の値。PT3）だけ。蓄積の UAV、TLAS、幾何の表、材質と光とエネルギーの表（リング）、テクスチャ、
        // 環境のキューブ、空の表は Bindless で引くので、記述子テーブルは置かない（旗が要る。AO・環境の光と同じ）。サンプラーは static sampler 2 つ（s0 線形・繰り返し、
        // s1 線形・端で止める。描画の g_LinearWrapSampler・g_LinearClampSampler と同じ番号と形。Common.hlsli を読むので番号を合わせる）
        std::array<CD3DX12_ROOT_PARAMETER1, kParameterCount> parameters{};
        parameters[kParameterPathTrace].InitAsConstantBufferView(kPathTraceRegister);
        parameters[kParameterSky].InitAsConstantBufferView(kSkyBufferSlot);
        const std::array<CD3DX12_STATIC_SAMPLER_DESC, 2> samplers{
            CD3DX12_STATIC_SAMPLER_DESC(kLinearWrapSamplerRegister, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_WRAP,
                D3D12_TEXTURE_ADDRESS_MODE_WRAP),
            CD3DX12_STATIC_SAMPLER_DESC(kLinearClampSamplerRegister, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                D3D12_TEXTURE_ADDRESS_MODE_CLAMP),
        };
        CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC desc{};
        desc.Init_1_1(kParameterCount, parameters.data(), static_cast<UINT>(samplers.size()), samplers.data(), D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED);
        Microsoft::WRL::ComPtr<ID3DBlob> blob;
        Microsoft::WRL::ComPtr<ID3DBlob> error;
        HRESULT result = D3DX12SerializeVersionedRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1_1, blob.GetAddressOf(), error.GetAddressOf());
        if (FAILED(result)) {
            const std::string reason = error ? std::string(static_cast<const char*>(error->GetBufferPointer()), error->GetBufferSize()) : std::string();
            ENGINE_LOG_ERROR(std::format("failed: D3DX12SerializeVersionedRootSignature for path tracing (hr=0x{:08X}). {}", static_cast<unsigned int>(result), reason));
            return false;
        }
        result = m_device->GetDevice()->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(m_rootSignature.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateRootSignature for path tracing (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_rootSignature->SetName(L"PathTraceRootSignature");
        return true;
    }

    bool PathTracePass::CreatePipelineState(const std::filesystem::path& shaderDirectory) {
        const std::filesystem::path path = shaderDirectory / "PathTraceCS.cso";
        const std::optional<std::string> code = TryReadFile(path);
        if (!code) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the path tracing compute shader ({}).", PathToUtf8(path)));
            return false;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature = m_rootSignature.Get();
        pipeline.CS = { code->data(), code->size() };
        const HRESULT result = m_device->GetDevice()->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(m_pipelineState.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateComputePipelineState for {} (hr=0x{:08X}).", PathToUtf8(path), static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_pipelineState->SetName(L"PSO PathTraceCS");
        return true;
    }

    bool PathTracePass::EnsureViewResources(RenderViewId view, bool& outRecreated) {
        outRecreated = false;
        ViewResources& resources = m_views[static_cast<std::size_t>(view)];
        if (resources.m_width <= 0 || resources.m_height <= 0) {
            return false;
        }
        const auto width = static_cast<std::uint32_t>(resources.m_width);
        const auto height = static_cast<std::uint32_t>(resources.m_height);
        const std::uint32_t pixelCount = width * height;
        const bool isSameSize = resources.m_accumulation != nullptr && resources.m_accumulation->GetElementCount() == pixelCount && resources.m_average.IsCreated() &&
            resources.m_average.GetDesc().m_width == width && resources.m_average.GetDesc().m_height == height;
        if (isSameSize) {
            return true;
        }
        ReleaseViewResources(view);
        outRecreated = true;
        const bool isEditor = view == RenderViewId::Editor;
        GpuBufferDesc desc;
        desc.m_kind = GpuBufferKind::Structured;
        desc.m_elementSize = kAccumulationStride;
        desc.m_elementCount = pixelCount;
        desc.m_isUnorderedAccess = true;
        desc.m_name = isEditor ? L"PathTraceAccumulationEditor" : L"PathTraceAccumulation";
        resources.m_accumulation = GpuBuffer::Create(*m_device, desc);
        if (resources.m_accumulation == nullptr ||
            !resources.m_average.Create(*m_device, { width, height, RenderTargetColorFormat::Rgba16Float, RenderTargetDepthFormat::None }, isEditor ? L"PathTraceAverageEditor" : L"PathTraceAverage")) {
            ReleaseViewResources(view);
            return false; // Error は GpuBuffer か RenderTarget が出す
        }
        return true;
    }

    void PathTracePass::ReleaseViewResources(RenderViewId view) {
        ViewResources& resources = m_views[static_cast<std::size_t>(view)];
        resources.m_accumulation.reset(); // 資源と枡は遅延解放の列へ（GpuBuffer の決まり）
        resources.m_average.Destroy();
    }

    void PathTracePass::RecordReadback(RenderContext& context, ViewResources& resources) {
        const std::uint64_t bytes = resources.m_accumulation->GetByteSize();
        if (m_readbackBuffer == nullptr || m_readbackBytes != bytes) {
            if (m_readbackBuffer != nullptr) {
                m_device->ReleaseLater(std::move(m_readbackBuffer));
            }
            const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_READBACK);
            const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Buffer(bytes);
            const HRESULT result = m_device->GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                IID_PPV_ARGS(m_readbackBuffer.GetAddressOf()));
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the path tracing readback ({} bytes, hr=0x{:08X}).", bytes, static_cast<unsigned int>(result)));
                m_readbackBuffer.Reset();
                m_readbackBytes = 0;
                return;
            }
            (void)m_readbackBuffer->SetName(L"PathTraceReadback");
            m_readbackBytes = bytes;
        }
        const GpuMarkerScope marker(context.m_device, context.m_commandList, L"PathTraceReadback");
        context.m_stateTracker.Transition(resources.m_accumulation->GetTrackedResource(), D3D12_RESOURCE_STATE_COPY_SOURCE);
        context.m_stateTracker.Flush(context.m_commandList);
        context.m_commandList->CopyBufferRegion(m_readbackBuffer.Get(), 0, resources.m_accumulation->GetResource(), 0, bytes);
        m_readbackWidth = static_cast<std::uint32_t>(resources.m_width);
        m_readbackHeight = static_cast<std::uint32_t>(resources.m_height);
        m_isReadbackRecorded = true;
    }

    void PathTracePass::Reset() {
        m_sampleCount = 0;
        m_elapsedSeconds = 0.0;
        m_resetTime = std::chrono::steady_clock::now();
        m_isResetRequested = false;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
