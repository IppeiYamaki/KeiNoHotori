#include "Engine/Render/FireVolumePass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/FireVolume/FireVolumeBlueNoise.h"
#include "Engine/Graphics/FireVolume/FireVolumeHeat.h"
#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GpuMarkerScope.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Graphics/Vegetation/VegetationCulling.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/SceneTargetPass.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 計算シェーダーの 1 つの群のスレッドの数（FireVolumeCommon.hlsli の FIRE_GROUP_SIZE と同じ）。
        constexpr std::uint32_t kGroupSize = 8;
        constexpr std::uint32_t kGroupsX = (kFireVolumeGridX + kGroupSize - 1) / kGroupSize;
        constexpr std::uint32_t kGroupsY = (kFireVolumeGridY + kGroupSize - 1) / kGroupSize;
        constexpr std::uint32_t kGroupsZ = (kFireVolumeGridZ + kGroupSize - 1) / kGroupSize;

        /// @brief 資源の番号（b12）の並び（FireVolumeCommon.hlsli の FIRE_SLOT_* と同じ）。
        constexpr std::uint32_t kSlotVelocity = 0;
        constexpr std::uint32_t kSlotScalars = 1;
        constexpr std::uint32_t kSlotOutput = 2;
        constexpr std::uint32_t kSlotCurl = 3;
        constexpr std::uint32_t kSlotPressure = 4;
        constexpr std::uint32_t kSlotDivergence = 5;
        constexpr std::uint32_t kSlotColor = 6;
        constexpr std::uint32_t kSlotSparks = 7;     ///< 火の粉（FireVolumeSparksCS の FIRE_SLOT_SPARKS）
        constexpr std::uint32_t kSlotSparkCount = 8; ///< 粒の数（値。FIRE_SLOT_SPARK_COUNT）
        constexpr std::uint32_t kSlotCount = 9;
        static_assert(kSlotCount <= kComputeIndexCount, "the fire volume shaders use more resource indices than the compute root signature has.");

        /// @brief 描く計算シェーダーの 1 つの群のスレッドの数（2D。FireVolumeRender.hlsli の FIRE_RENDER_GROUP_SIZE と同じ）。
        constexpr std::uint32_t kRenderGroupSize = 8;

        /// @brief 描く計算シェーダーの資源の番号（b12）の並び（FireVolumeRender.hlsli の FIRE_RENDER_SLOT_* と同じ）。
        constexpr std::uint32_t kRenderSlotSceneDepth = 0;
        constexpr std::uint32_t kRenderSlotDistance = 1;
        constexpr std::uint32_t kRenderSlotScalars = 2;
        constexpr std::uint32_t kRenderSlotOutput = 3;
        constexpr std::uint32_t kRenderSlotHalfDistance = 4;
        constexpr std::uint32_t kRenderSlotPreviousScalars = 5; ///< 1 つ前の刻みの場（刻みの間を混ぜる）
        constexpr std::uint32_t kRenderSlotBlueNoise = 6;       ///< 青いノイズの表（StructuredBuffer<float>）
        constexpr std::uint32_t kRenderSlotCount = 7;
        static_assert(kRenderSlotCount <= kComputeIndexCount, "the fire volume render shaders use more resource indices than the compute root signature has.");

        /// @brief 火の粉の 1 粒（FireVolumeSparksCS の struct FireSpark と同じ並び）と、計算の群のスレッドの数。
        constexpr std::uint32_t kSparkStride = 32;
        constexpr std::uint32_t kSparkGroupSize = 64;

        /// @brief 火の粉を描く定数（b7。FireVolumeSparkVS の cbuffer FireVolumeSparks と同じ並び）。
        struct FireVolumeSparkCB final {
            Vector3 g_sparkBoxMin;
            std::uint32_t g_sparkBufferIndex = 0;
            float g_sparkBrightness = 0.0f;
            float g_sparkSize = 0.0f;
            float g_sparkPadding[2] = {};
        };
        static_assert(sizeof(FireVolumeSparkCB) == 32, "FireVolumeSparkCB must match cbuffer FireVolumeSparks.");

        /// @brief 全画面の三角形の頂点の数（FullScreenVS が SV_VertexID 0〜2 から作る）。
        constexpr UINT kFullScreenVertexCount = 3;

        /// @brief 戻す PS の定数（b7。FireVolumeCompositePS の cbuffer FireVolumeComposite と同じ並び）。
        struct FireVolumeCompositeCB final {
            std::uint32_t g_compositeColorIndex = 0;
            std::uint32_t g_compositeDistanceIndex = 0;
            std::uint32_t g_compositeHalfSize[2] = {};
            std::uint32_t g_compositeHalfDistanceIndex = 0;
            std::uint32_t g_compositePadding[3] = {};
        };
        static_assert(sizeof(FireVolumeCompositeCB) == 32, "FireVolumeCompositeCB must match cbuffer FireVolumeComposite.");

        [[nodiscard]] std::unique_ptr<ComputeTexture> CreateViewTexture(GraphicsDevice& device, ComputeTextureFormat format, std::uint32_t width, std::uint32_t height,
            const wchar_t* name) {
            ComputeTextureDesc desc;
            desc.m_dimension = ComputeTextureDimension::Texture2D;
            desc.m_format = format;
            desc.m_width = width;
            desc.m_height = height;
            desc.m_depth = 1;
            desc.m_name = name;
            return ComputeTexture::Create(device, desc);
        }

        /// @brief 断面の定数（b7。FireVolumeSliceVS / PS の cbuffer FireVolumeSlice と同じ並び）。
        struct FireVolumeSliceCB final {
            Vector3 g_sliceBoxMin;
            float g_slicePosition = 0.5f;
            Vector3 g_sliceBoxSize;
            std::uint32_t g_sliceMode = 0;
            std::uint32_t g_sliceTextureIndex = 0;
            std::uint32_t g_slicePadding[3] = {};
        };
        static_assert(sizeof(FireVolumeSliceCB) == 48, "FireVolumeSliceCB must match cbuffer FireVolumeSlice.");

        /// @brief 計算シェーダーの名前（ComputeStage の順）。
        constexpr std::array<std::string_view, 8> kComputeShaderNames = {
            "FireVolumeClearCS", "FireVolumeAdvectScalarsCS", "FireVolumeAdvectVelocityCS", "FireVolumeCurlCS",
            "FireVolumeForcesCS", "FireVolumeDivergenceCS", "FireVolumePressureCS", "FireVolumeProjectCS",
        };

        [[nodiscard]] Vector3 GetBoxSize() {
            return Vector3(static_cast<float>(kFireVolumeGridX), static_cast<float>(kFireVolumeGridY), static_cast<float>(kFireVolumeGridZ)) * kFireVolumeCellSize;
        }

        /// @brief 火の箱が、この視点の視錐台に入るか（面を作れない視点は、入らないと扱う）。
        [[nodiscard]] bool IsBoxInView(const Vector3& boxMin, const RenderView& view) {
            const auto planes = TryMakeVegetationFrustumPlanes(view.m_view * view.m_projection);
            if (!planes) {
                return false;
            }
            const Vector3 boxMax = boxMin + GetBoxSize();
            return std::all_of(planes->begin(), planes->end(), [&](const Vector4& plane) {
                // 面の内側へいちばん進んだ角が外なら、箱は全部が外
                const float x = plane.x >= 0.0f ? boxMax.x : boxMin.x;
                const float y = plane.y >= 0.0f ? boxMax.y : boxMin.y;
                const float z = plane.z >= 0.0f ? boxMax.z : boxMin.z;
                return plane.x * x + plane.y * y + plane.z * z + plane.w >= 0.0f;
            });
        }

        [[nodiscard]] std::unique_ptr<ComputeTexture> CreateGridTexture(GraphicsDevice& device, ComputeTextureFormat format, const wchar_t* name) {
            ComputeTextureDesc desc;
            desc.m_dimension = ComputeTextureDimension::Texture3D;
            desc.m_format = format;
            desc.m_width = kFireVolumeGridX;
            desc.m_height = kFireVolumeGridY;
            desc.m_depth = kFireVolumeGridZ;
            desc.m_name = name;
            return ComputeTexture::Create(device, desc);
        }
    } // namespace

    FireVolumePass::FireVolumePass(SceneTargetPass& sceneTargetPass) : m_sceneTargetPass(&sceneTargetPass) {}

    FireVolumePass::~FireVolumePass() { Finalize(); }

    bool FireVolumePass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_device != nullptr) {
            return true;
        }
        m_device = &device;
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_sliceShader = renderSystem.GetStandardShader(StandardShader::FireVolumeSlice);
        if (m_sliceShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard FireVolumeSlice shader is not loaded.");
            Finalize();
            return false;
        }
        m_compositeShader = renderSystem.GetStandardShader(StandardShader::FireVolumeComposite);
        if (m_compositeShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard FireVolumeComposite shader is not loaded.");
            Finalize();
            return false;
        }
        m_depthShader = renderSystem.LoadEngineComputeShader("FireVolumeDepthCS");
        m_raymarchShader = renderSystem.LoadEngineComputeShader("FireVolumeRaymarchCS");
        m_heatShader = renderSystem.LoadEngineComputeShader("FireVolumeHeatCS");
        m_sparkShader = renderSystem.LoadEngineComputeShader("FireVolumeSparksCS");
        m_sparkDrawShader = renderSystem.GetStandardShader(StandardShader::FireVolumeSpark);
        if (m_depthShader == nullptr || m_raymarchShader == nullptr || m_heatShader == nullptr || m_sparkShader == nullptr || m_sparkDrawShader == nullptr) {
            Finalize(); // Error は RenderSystem が出す
            return false;
        }
        m_blackbody = MakeFireVolumeBlackbodyTable();
        m_heatReadback.Initialize(device);
        for (std::size_t stage = 0; stage < kStageCount; ++stage) {
            m_computeShaders[stage] = renderSystem.LoadEngineComputeShader(kComputeShaderNames[stage]);
            if (m_computeShaders[stage] == nullptr) {
                Finalize(); // Error は RenderSystem が出す
                return false;
            }
        }
        // メインの視点の大きさは、起動の後に OnResize が来ないことがある（窓の大きさが替わらない Release）。今の出力の大きさで、描く的を作れるようにしておく
        ViewTextures& mainTextures = m_viewTextures[static_cast<std::size_t>(RenderViewId::Main)];
        mainTextures.m_requestedWidth = renderSystem.GetOutputWidth();
        mainTextures.m_requestedHeight = renderSystem.GetOutputHeight();
        return true;
    }

    void FireVolumePass::Finalize() {
        // テクスチャは、手放すと遅延解放の列へ渡る（ComputeTexture のデストラクタ）
        m_velocity = {};
        m_scalars = {};
        m_curl.reset();
        m_pressure.reset();
        m_divergence.reset();
        for (ViewTextures& textures : m_viewTextures) {
            textures.m_distance.reset();
            textures.m_color.reset();
            textures.m_halfDistance.reset();
            textures.m_width = 0;
            textures.m_height = 0;
            textures.m_hasWarnedCreateFailure = false;
        }
        if (m_heatTicket.IsValid()) {
            m_heatReadback.Discard(m_heatTicket);
            m_heatTicket = {};
        }
        m_heatReadback.Finalize();
        m_heatBuffer.reset();
        m_blueNoiseBuffer.reset();
        m_hasBlueNoiseCreationFailed = false;
        m_lastSparkFrameSerial = 0;
        m_heatTarget.reset();
        m_heatShader.reset();
        m_hasHeatCreationFailed = false;
        m_hasSparkCreationFailed = false;
        m_needsSparkReset = false;
        m_sparkBuffer.reset();
        m_sparkShader.reset();
        m_sparkDrawShader.reset();
        m_computeShaders = {};
        m_depthShader.reset();
        m_raymarchShader.reset();
        m_compositeShader.reset();
        m_sliceShader.reset();
        m_pipelineStates = nullptr;
        m_device = nullptr;
        m_activeVolumeId = 0;
        m_lastStepSerial = 0;
        m_needsClear = false;
        m_hasCreationFailed = false;
        m_hasWarnedMultiple = false;
    }

    bool FireVolumePass::CreateGrid() {
        const auto halfFloat = ComputeTextureFormat::R16G16B16A16Float;
        m_velocity[0] = CreateGridTexture(*m_device, halfFloat, L"FireVolume.Velocity0");
        m_velocity[1] = CreateGridTexture(*m_device, halfFloat, L"FireVolume.Velocity1");
        m_scalars[0] = CreateGridTexture(*m_device, halfFloat, L"FireVolume.Scalars0");
        m_scalars[1] = CreateGridTexture(*m_device, halfFloat, L"FireVolume.Scalars1");
        m_curl = CreateGridTexture(*m_device, halfFloat, L"FireVolume.Curl");
        m_pressure = CreateGridTexture(*m_device, ComputeTextureFormat::R32Float, L"FireVolume.Pressure");
        m_divergence = CreateGridTexture(*m_device, ComputeTextureFormat::R32Float, L"FireVolume.Divergence");
        if (m_velocity[0] == nullptr || m_velocity[1] == nullptr || m_scalars[0] == nullptr || m_scalars[1] == nullptr || m_curl == nullptr || m_pressure == nullptr ||
            m_divergence == nullptr) {
            m_velocity = {};
            m_scalars = {};
            m_curl.reset();
            m_pressure.reset();
            m_divergence.reset();
            return false; // Error は ComputeTexture が出す
        }
        return true;
    }

    void FireVolumePass::OnResize(RenderViewId view, int width, int height) {
        const auto index = static_cast<std::size_t>(view);
        if (index >= m_viewTextures.size()) {
            return;
        }
        m_viewTextures[index].m_requestedWidth = width;
        m_viewTextures[index].m_requestedHeight = height;
    }

    void FireVolumePass::PrepareFrame(const RenderFrame& frame) {
        if (m_device == nullptr || frame.m_queue.GetFireVolumeItems().empty()) {
            return;
        }
        if (m_velocity[0] == nullptr && !m_hasCreationFailed) {
            m_hasCreationFailed = !CreateGrid();
            m_needsClear = !m_hasCreationFailed;
        }
        // 熱の和を書くバッファ（作れなければ、明かりは Scene の既定のまま。Error は GpuBuffer が出す）
        if (m_heatBuffer == nullptr && !m_hasCreationFailed && !m_hasHeatCreationFailed) {
            GpuBufferDesc desc;
            desc.m_kind = GpuBufferKind::Structured;
            desc.m_elementSize = sizeof(float) * 4;
            desc.m_elementCount = kFireVolumeHeatGroupCount;
            desc.m_isUnorderedAccess = true;
            desc.m_name = L"FireVolume.Heat";
            m_heatBuffer = GpuBuffer::Create(*m_device, desc);
            m_hasHeatCreationFailed = m_heatBuffer == nullptr;
        }
        // 火の粉（全部が消えている 0 の中身で作る。作れなければ火の粉を描かない。Error は GpuBuffer が出す）
        if (m_sparkBuffer == nullptr && !m_hasCreationFailed && !m_hasSparkCreationFailed) {
            GpuBufferDesc desc;
            desc.m_kind = GpuBufferKind::Structured;
            desc.m_elementSize = kSparkStride;
            desc.m_elementCount = kFireVolumeSparkCount;
            desc.m_isUnorderedAccess = true;
            desc.m_name = L"FireVolume.Sparks";
            const std::vector<std::byte> zeros(static_cast<std::size_t>(kSparkStride) * kFireVolumeSparkCount);
            m_sparkBuffer = GpuBuffer::Create(*m_device, desc, zeros);
            m_hasSparkCreationFailed = m_sparkBuffer == nullptr;
        }
        // 歩きの始めをずらす青いノイズの表（1 回だけ作る。作れなければ画素の位置の式でずらす。Error は GpuBuffer が出す）
        if (m_blueNoiseBuffer == nullptr && !m_hasCreationFailed && !m_hasBlueNoiseCreationFailed) {
            const std::vector<float> noise = MakeFireVolumeBlueNoise();
            GpuBufferDesc desc;
            desc.m_kind = GpuBufferKind::Structured;
            desc.m_elementSize = sizeof(float);
            desc.m_elementCount = static_cast<std::uint32_t>(noise.size());
            desc.m_name = L"FireVolume.BlueNoise";
            m_blueNoiseBuffer = GpuBuffer::Create(*m_device, desc, std::as_bytes(std::span<const float>(noise)));
            m_hasBlueNoiseCreationFailed = m_blueNoiseBuffer == nullptr;
        }
        // 深度を読むため、多重サンプルの場面の深度の解決の的を、AO が無くても作ってもらう（E1。2 回目からは何もしない）
        m_sceneTargetPass->RequireDepthResolveTarget();
        for (std::size_t index = 0; index < m_viewTextures.size(); ++index) {
            PrepareViewTextures(m_viewTextures[index], static_cast<RenderViewId>(index));
        }
    }

    void FireVolumePass::PrepareViewTextures(ViewTextures& textures, RenderViewId view) {
        const int width = textures.m_requestedWidth;
        const int height = textures.m_requestedHeight;
        if (width <= 0 || height <= 0 || (width == textures.m_width && height == textures.m_height && textures.m_color != nullptr)) {
            return;
        }
        if (width == textures.m_width && height == textures.m_height && textures.m_hasWarnedCreateFailure) {
            return; // 同じ大きさで作れなかった（大きさが変わるまで作り直さない）
        }
        // 古い的は遅延解放の列へ渡る（ComputeTexture のデストラクタ）
        const auto fullWidth = static_cast<std::uint32_t>(width);
        const auto fullHeight = static_cast<std::uint32_t>(height);
        textures.m_distance = CreateViewTexture(*m_device, ComputeTextureFormat::R32Float, fullWidth, fullHeight, L"FireVolume.Distance");
        textures.m_color = CreateViewTexture(*m_device, ComputeTextureFormat::R16G16B16A16Float, GetFireVolumeHalfExtent(fullWidth), GetFireVolumeHalfExtent(fullHeight),
            L"FireVolume.HalfColor");
        textures.m_halfDistance = CreateViewTexture(*m_device, ComputeTextureFormat::R32Float, GetFireVolumeHalfExtent(fullWidth), GetFireVolumeHalfExtent(fullHeight),
            L"FireVolume.HalfDistance");
        textures.m_width = width;
        textures.m_height = height;
        if (textures.m_distance == nullptr || textures.m_color == nullptr || textures.m_halfDistance == nullptr) {
            textures.m_distance.reset();
            textures.m_color.reset();
            textures.m_halfDistance.reset();
            if (!textures.m_hasWarnedCreateFailure) {
                ENGINE_LOG_WARN(std::format("the fire volume textures ({} view) cannot be created for {} x {}; the fire is not drawn in that view until the size changes.",
                    GetRenderViewName(view), width, height));
                textures.m_hasWarnedCreateFailure = true;
            }
            return;
        }
        textures.m_hasWarnedCreateFailure = false;
    }

    void FireVolumePass::Draw(RenderContext& context) {
        const std::span<const FireVolumeItem> items = context.m_frame.m_queue.GetFireVolumeItems();
        if (items.empty() || m_velocity[0] == nullptr) {
            return;
        }
        if (items.size() > 1 && !m_hasWarnedMultiple) {
            ENGINE_LOG_WARN("FireVolumePass draws only the first fire volume of a frame.");
            m_hasWarnedMultiple = true;
        }
        const FireVolumeItem& item = items.front();
        if (item.m_volumeId != m_activeVolumeId) {
            m_activeVolumeId = item.m_volumeId;
            m_lastStepSerial = 0;
            m_lastSparkFrameSerial = 0;
            m_needsClear = true;
            m_needsSparkReset = true; // 前の持ち主の火の粉も消す
        }
        if (!IsBoxInView(item.m_boxMin, context.GetView())) {
            // 見えない視点では、計算も体積も描かない。箱の外へ舞い上がった火の粉は見えることがあるので描く
            if (!m_needsClear && m_sceneTargetPass->FindActiveTarget(context) != nullptr) {
                DrawSparks(context, item);
            }
            return;
        }
        if (m_needsClear) {
            RecordClear(context);
        }
        bool didStep = false;
        if (item.m_stepSerial != m_lastStepSerial && item.m_stepCount > 0 && !m_needsClear) {
            m_lastStepSerial = item.m_stepSerial;
            const FireVolumeStepCB constants = MakeFireVolumeStepCB(item.m_settings, item.m_time);
            const std::uint32_t pressureIterations = GetFireVolumePressureIterations(item.m_settings);
            for (std::uint32_t step = 0; step < std::min(item.m_stepCount, GetFireVolumeMaxStepsPerFrame(item.m_settings)); ++step) {
                RecordStep(context, constants, pressureIterations);
            }
            didStep = true;
        }
        if (m_needsClear) {
            return;
        }
        // 火の粉は、刻みでなくフレームごとに 1 回進める（刻みが 30 回/秒でも、粒がかくつかないように）
        if (item.m_frameSerial != m_lastSparkFrameSerial) {
            m_lastSparkFrameSerial = item.m_frameSerial;
            UpdateSparks(context, item);
        }
        // 熱は、刻みを進めた視点で集める（1 フレーム 1 回。Main で見えず Editor で進んだフレームも、明かりが動く）
        UpdateHeat(context, item, didStep);
        DrawVolume(context, item);
        DrawSparks(context, item);
        if (item.m_sliceMode != FireVolumeSliceMode::None) {
            DrawSlice(context, item);
        }
    }

    void FireVolumePass::UpdateHeat(RenderContext& context, const FireVolumeItem& item, bool shouldRecord) {
        if (m_heatBuffer == nullptr) {
            return;
        }
        // 前の頼みが済んでいれば、まとめて Component の入れ物へ書く（Component が消えていれば捨てる）
        if (m_heatTicket.IsValid()) {
            std::array<std::array<float, 4>, kFireVolumeHeatGroupCount> groups{};
            const GpuReadbackStatus status = m_heatReadback.Poll(m_heatTicket, std::as_writable_bytes(std::span(groups)));
            if (status == GpuReadbackStatus::Pending) {
                return;
            }
            if (status == GpuReadbackStatus::Ready) {
                if (const std::shared_ptr<FireVolumeHeatFeedback> target = m_heatTarget.lock()) {
                    target->m_stats = SumFireVolumeHeat(groups);
                }
            }
            m_heatTicket = {};
            m_heatTarget.reset();
        }
        if (!shouldRecord || item.m_heatFeedback == nullptr || (m_heatFrame++ % kFireVolumeHeatInterval) != 0) {
            return;
        }
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreateCompute(*m_heatShader);
        const FireVolumeStepCB constants = MakeFireVolumeStepCB(item.m_settings, item.m_time);
        if (pipelineState == nullptr || !context.BindComputePipeline(pipelineState) ||
            !context.SetComputeConstants(std::as_bytes(std::span<const FireVolumeStepCB>(&constants, 1)))) {
            return;
        }
        ResourceStateTracker& tracker = context.m_stateTracker;
        tracker.Transition(m_scalars[0]->GetTrackedResource(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        tracker.Transition(m_heatBuffer->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        std::array<std::uint32_t, kSlotCount> indices{};
        indices[kSlotScalars] = m_scalars[0]->GetSrvIndex();
        indices[kSlotOutput] = m_heatBuffer->GetUavIndex();
        context.SetComputeIndices(indices);
        context.DispatchCompute(kFireVolumeGridX / kFireVolumeHeatGroupSize, kFireVolumeGridY / kFireVolumeHeatGroupSize, kFireVolumeGridZ / kFireVolumeHeatGroupSize);
        // 読み戻しの写し（UNORDERED_ACCESS から COPY_SOURCE へ移して写し、戻す）。区切りの終わりにバッファを COMMON へ戻す（GpuBuffer の決まり）
        m_heatTicket = m_heatReadback.RecordCopy(context.m_commandList, tracker, *m_heatBuffer);
        if (m_heatTicket.IsValid()) {
            m_heatTarget = item.m_heatFeedback;
        }
        tracker.Transition(m_heatBuffer->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        tracker.Flush(context.m_commandList);
    }

    void FireVolumePass::UpdateSparks(RenderContext& context, const FireVolumeItem& item) {
        if (m_sparkBuffer == nullptr || !(item.m_frameSeconds > 0.0f)) {
            return;
        }
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreateCompute(*m_sparkShader);
        // このフレームの時間を 1 回で進める（時間は刻みの間も進む値。粒の乱れの種がフレームごとに替わるように）
        const float renderTime = item.m_time + std::clamp(item.m_stepBlend, 0.0f, 1.0f) * GetFireVolumeStepSeconds(item.m_settings);
        FireVolumeStepCB constants = MakeFireVolumeStepCB(item.m_settings, renderTime);
        constants.g_fireDeltaTime = item.m_frameSeconds;
        if (pipelineState == nullptr || !context.BindComputePipeline(pipelineState) ||
            !context.SetComputeConstants(std::as_bytes(std::span<const FireVolumeStepCB>(&constants, 1)))) {
            return;
        }
        ResourceStateTracker& tracker = context.m_stateTracker;
        tracker.Transition(m_velocity[0]->GetTrackedResource(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        tracker.Transition(m_scalars[0]->GetTrackedResource(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        tracker.Transition(m_sparkBuffer->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        std::array<std::uint32_t, kSlotCount> indices{};
        indices[kSlotVelocity] = m_velocity[0]->GetSrvIndex();
        indices[kSlotScalars] = m_scalars[0]->GetSrvIndex();
        indices[kSlotSparks] = m_sparkBuffer->GetUavIndex();
        // 粒の数の上の 1 ビットは「全部消す」の印（FireVolumeSparksCS の FIRE_SPARK_RESET_BIT）
        indices[kSlotSparkCount] = kFireVolumeSparkCount | (m_needsSparkReset ? 0x80000000u : 0u);
        context.SetComputeIndices(indices);
        context.DispatchCompute((kFireVolumeSparkCount + kSparkGroupSize - 1) / kSparkGroupSize, 1, 1);
        // 区切りの終わりにバッファを COMMON へ戻す（GpuBuffer の決まり。描く VS は COMMON のまま読む）
        tracker.Transition(m_sparkBuffer->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        tracker.Flush(context.m_commandList);
        m_needsSparkReset = false;
    }

    void FireVolumePass::DrawSparks(RenderContext& context, const FireVolumeItem& item) {
        if (m_sparkBuffer == nullptr || m_needsSparkReset || !(item.m_render.m_sparkBrightness > 0.0f)) {
            return; // 消す前の、前の持ち主の火の粉は描かない
        }
        PipelineStateKey key{};
        key.m_shader = m_sparkDrawShader.get();
        key.m_shaderVersion = m_sparkDrawShader->GetVersion();
        key.m_rasterizer = RasterizerStateType::CullNone;
        key.m_depthStencil = DepthStencilStateType::ReadOnly;
        key.m_blend = BlendStateType::Additive;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
        if (pipelineState == nullptr) {
            return; // Error は PipelineStateCache が出す
        }
        FireVolumeSparkCB constants;
        constants.g_sparkBoxMin = item.m_boxMin;
        constants.g_sparkBufferIndex = m_sparkBuffer->GetSrvIndex();
        constants.g_sparkBrightness = item.m_render.m_sparkBrightness;
        constants.g_sparkSize = std::max(item.m_render.m_sparkSize, 0.0005f);
        const std::optional<UploadAllocation> allocation = context.m_device.GetUploadRing().TryAllocate(sizeof(FireVolumeSparkCB), UploadRing::kDefaultAlignment);
        if (!allocation) {
            return; // Error は UploadRing が出す
        }
        std::memcpy(allocation->m_cpu, &constants, sizeof(constants));
        const GpuMarkerScope marker(context.m_device, context.m_commandList, L"FireVolumeSparks");
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        commandList->SetPipelineState(pipelineState);
        commandList->SetGraphicsRootConstantBufferView(kRootParameterSkyCB, allocation->m_gpu);
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        commandList->DrawInstanced(4, kFireVolumeSparkCount, 0, 0);
    }

    void FireVolumePass::DrawVolume(RenderContext& context, const FireVolumeItem& item) {
        const auto viewIndex = static_cast<std::size_t>(context.m_viewFrame.m_id);
        if (viewIndex >= m_viewTextures.size()) {
            return;
        }
        ViewTextures& textures = m_viewTextures[viewIndex];
        RenderTarget* const sceneTarget = m_sceneTargetPass->FindActiveTarget(context);
        if (sceneTarget == nullptr || textures.m_color == nullptr) {
            return; // 場面の的に描かないフレームか、描く的が無い（Warn は PrepareViewTextures が出す）
        }
        const RenderTargetDesc& targetDesc = sceneTarget->GetDesc();
        if (static_cast<int>(targetDesc.m_width) != textures.m_width || static_cast<int>(targetDesc.m_height) != textures.m_height ||
            !m_sceneTargetPass->CanResolveDepth(context, *sceneTarget)) {
            return; // 大きさの違うフレーム（次のフレームの前に作り直す）か、深度を読めない視点
        }
        ID3D12PipelineState* const depthPipeline = m_pipelineStates->FindOrCreateCompute(*m_depthShader);
        ID3D12PipelineState* const raymarchPipeline = m_pipelineStates->FindOrCreateCompute(*m_raymarchShader);
        if (depthPipeline == nullptr || raymarchPipeline == nullptr) {
            return; // Error は PipelineStateCache が出す
        }

        // 定数（行列と位置と大きさは、この視点の物）
        const RenderView& view = context.GetView();
        FireVolumeRenderCB constants = MakeFireVolumeRenderCB(item.m_render, m_blackbody);
        bool isInvertible = false;
        constants.g_fireInverseViewProjection = (view.m_view * view.m_projection).Inverse(&isInvertible);
        if (!isInvertible) {
            return;
        }
        const Vector3 boxSize = GetBoxSize();
        constants.g_fireCameraPosition[0] = view.m_position.x;
        constants.g_fireCameraPosition[1] = view.m_position.y;
        constants.g_fireCameraPosition[2] = view.m_position.z;
        constants.g_fireBoxMin[0] = item.m_boxMin.x;
        constants.g_fireBoxMin[1] = item.m_boxMin.y;
        constants.g_fireBoxMin[2] = item.m_boxMin.z;
        constants.g_fireBoxSize[0] = boxSize.x;
        constants.g_fireBoxSize[1] = boxSize.y;
        constants.g_fireBoxSize[2] = boxSize.z;
        constants.g_fireFullSize[0] = targetDesc.m_width;
        constants.g_fireFullSize[1] = targetDesc.m_height;
        constants.g_fireHalfSize[0] = GetFireVolumeHalfExtent(targetDesc.m_width);
        constants.g_fireHalfSize[1] = GetFireVolumeHalfExtent(targetDesc.m_height);
        // 刻みの間を混ぜる（前の場 m_scalars[1] と今の場 m_scalars[0]）。青いノイズの表が無ければ、画素の位置の式でずらす
        const bool isBlended = item.m_settings.m_isStepBlended && std::isfinite(item.m_stepBlend);
        constants.g_fireBlendScalars = isBlended ? 1u : 0u;
        constants.g_fireStepBlend = isBlended ? std::clamp(item.m_stepBlend, 0.0f, 1.0f) : 1.0f;
        if (m_blueNoiseBuffer == nullptr) {
            constants.g_fireBlueNoise = 0;
        }
        const std::span<const std::byte> constantBytes = std::as_bytes(std::span<const FireVolumeRenderCB>(&constants, 1));

        // 1. 深度を 1 サンプルで読める的にする（多重サンプルなら解決する。描く先が深度の的に替わるので、3. で場面の的を置き直す）
        RenderTarget& depthSource = m_sceneTargetPass->ResolveDepth(context, *sceneTarget);
        ResourceStateTracker& tracker = context.m_stateTracker;

        // 2. 深度を距離に写し（全解像度）、半分の解像度で歩く
        {
            const GpuMarkerScope marker(context.m_device, context.m_commandList, L"FireVolumeRaymarch");
            if (!context.BindComputePipeline(depthPipeline) || !context.SetComputeConstants(constantBytes)) {
                context.BindTarget(*sceneTarget);
                return;
            }
            tracker.Transition(depthSource.GetDepth(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            tracker.Transition(textures.m_distance->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            std::array<std::uint32_t, kRenderSlotCount> indices{};
            indices[kRenderSlotSceneDepth] = depthSource.GetDepthSrvIndex();
            indices[kRenderSlotDistance] = textures.m_distance->GetUavIndex();
            context.SetComputeIndices(indices);
            context.DispatchCompute((targetDesc.m_width + kRenderGroupSize - 1) / kRenderGroupSize, (targetDesc.m_height + kRenderGroupSize - 1) / kRenderGroupSize, 1);

            if (!context.BindComputePipeline(raymarchPipeline) || !context.SetComputeConstants(constantBytes)) {
                context.BindTarget(*sceneTarget);
                return;
            }
            tracker.Transition(textures.m_distance->GetTrackedResource(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            tracker.Transition(m_scalars[0]->GetTrackedResource(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            tracker.Transition(m_scalars[1]->GetTrackedResource(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            tracker.Transition(textures.m_color->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            tracker.Transition(textures.m_halfDistance->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            indices = {};
            indices[kRenderSlotDistance] = textures.m_distance->GetSrvIndex();
            indices[kRenderSlotScalars] = m_scalars[0]->GetSrvIndex();
            indices[kRenderSlotPreviousScalars] = m_scalars[1]->GetSrvIndex();
            // 青いノイズの表は COMMON のまま読む（読むだけ。GpuBuffer の決まり）
            indices[kRenderSlotBlueNoise] = m_blueNoiseBuffer != nullptr ? m_blueNoiseBuffer->GetSrvIndex() : 0u;
            indices[kRenderSlotOutput] = textures.m_color->GetUavIndex();
            indices[kRenderSlotHalfDistance] = textures.m_halfDistance->GetUavIndex();
            context.SetComputeIndices(indices);
            context.DispatchCompute((constants.g_fireHalfSize[0] + kRenderGroupSize - 1) / kRenderGroupSize,
                (constants.g_fireHalfSize[1] + kRenderGroupSize - 1) / kRenderGroupSize, 1);
        }

        // 3. 場面の的を置き直し（深度を DEPTH_WRITE へ戻す）、全画面の三角形で全解像度へ戻して加算で足す
        {
            const GpuMarkerScope marker(context.m_device, context.m_commandList, L"FireVolumeComposite");
            tracker.Transition(textures.m_color->GetTrackedResource(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            tracker.Transition(textures.m_distance->GetTrackedResource(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            tracker.Transition(textures.m_halfDistance->GetTrackedResource(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            context.BindTarget(*sceneTarget);
            PipelineStateKey key{};
            key.m_shader = m_compositeShader.get();
            key.m_shaderVersion = m_compositeShader->GetVersion();
            key.m_rasterizer = RasterizerStateType::CullBack;
            key.m_depthStencil = DepthStencilStateType::Disabled;
            key.m_blend = BlendStateType::PremultipliedAlpha; // 光 + 後ろ × 透過（H6）
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = context.GetTargetColorFormat();
            key.m_depthFormat = context.GetTargetDepthFormat();
            key.m_sampleCount = context.GetTargetSampleCount();
            ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
            if (pipelineState == nullptr) {
                return; // Error は PipelineStateCache が出す
            }
            FireVolumeCompositeCB compositeConstants;
            compositeConstants.g_compositeColorIndex = textures.m_color->GetSrvIndex();
            compositeConstants.g_compositeDistanceIndex = textures.m_distance->GetSrvIndex();
            compositeConstants.g_compositeHalfSize[0] = constants.g_fireHalfSize[0];
            compositeConstants.g_compositeHalfSize[1] = constants.g_fireHalfSize[1];
            compositeConstants.g_compositeHalfDistanceIndex = textures.m_halfDistance->GetSrvIndex();
            const std::optional<UploadAllocation> allocation = context.m_device.GetUploadRing().TryAllocate(sizeof(FireVolumeCompositeCB), UploadRing::kDefaultAlignment);
            if (!allocation) {
                return; // Error は UploadRing が出す
            }
            std::memcpy(allocation->m_cpu, &compositeConstants, sizeof(compositeConstants));
            ID3D12GraphicsCommandList* const commandList = context.m_commandList;
            commandList->SetPipelineState(pipelineState);
            commandList->SetGraphicsRootConstantBufferView(kRootParameterSkyCB, allocation->m_gpu);
            commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            commandList->DrawInstanced(kFullScreenVertexCount, 1, 0, 0);
        }
        // 描く先は場面の的のまま（深度は DEPTH_WRITE）。距離と火の色は PIXEL_SHADER_RESOURCE で終わる（次のフレームが遷移させる）
    }

    void FireVolumePass::RecordClear(RenderContext& context) {
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreateCompute(*m_computeShaders[kStageClear]);
        if (pipelineState == nullptr || !context.BindComputePipeline(pipelineState)) {
            return; // 次のフレームにもう一度試す
        }
        const FireVolumeStepCB constants;
        if (!context.SetComputeConstants(std::as_bytes(std::span<const FireVolumeStepCB>(&constants, 1)))) {
            return;
        }
        ResourceStateTracker& tracker = context.m_stateTracker;
        const std::array<ComputeTexture*, 7> textures = { m_velocity[0].get(), m_velocity[1].get(), m_scalars[0].get(), m_scalars[1].get(), m_curl.get(), m_pressure.get(), m_divergence.get() };
        for (ComputeTexture* const texture : textures) {
            tracker.Transition(texture->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            std::array<std::uint32_t, kSlotCount> indices{};
            indices[kSlotOutput] = texture->GetUavIndex();
            context.SetComputeIndices(indices);
            context.DispatchCompute(kGroupsX, kGroupsY, kGroupsZ);
        }
        m_needsClear = false;
    }

    void FireVolumePass::RecordStep(RenderContext& context, const FireVolumeStepCB& constants, std::uint32_t pressureIterations) {
        ResourceStateTracker& tracker = context.m_stateTracker;
        const auto toRead = [&tracker](ComputeTexture& texture) { tracker.Transition(texture.GetTrackedResource(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); };
        const auto toWrite = [&tracker](ComputeTexture& texture) { tracker.Transition(texture.GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS); };
        const auto bind = [&](ComputeStage stage) {
            ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreateCompute(*m_computeShaders[stage]);
            return pipelineState != nullptr && context.BindComputePipeline(pipelineState) &&
                   context.SetComputeConstants(std::as_bytes(std::span<const FireVolumeStepCB>(&constants, 1)));
        };
        const auto dispatch = [&](const std::array<std::uint32_t, kSlotCount>& indices) {
            context.SetComputeIndices(indices);
            context.DispatchCompute(kGroupsX, kGroupsY, kGroupsZ);
        };

        // 1. 温度・燃料・煙を運び、燃料を足して燃やす
        if (!bind(kStageAdvectScalars)) {
            return;
        }
        toRead(*m_velocity[0]);
        toRead(*m_scalars[0]);
        toWrite(*m_scalars[1]);
        std::array<std::uint32_t, kSlotCount> indices{};
        indices[kSlotVelocity] = m_velocity[0]->GetSrvIndex();
        indices[kSlotScalars] = m_scalars[0]->GetSrvIndex();
        indices[kSlotOutput] = m_scalars[1]->GetUavIndex();
        dispatch(indices);
        std::swap(m_scalars[0], m_scalars[1]);

        // 2. 速度を運ぶ
        if (!bind(kStageAdvectVelocity)) {
            return;
        }
        toWrite(*m_velocity[1]);
        indices = {};
        indices[kSlotVelocity] = m_velocity[0]->GetSrvIndex();
        indices[kSlotOutput] = m_velocity[1]->GetUavIndex();
        dispatch(indices);
        std::swap(m_velocity[0], m_velocity[1]);

        // 3. 渦を求める
        if (!bind(kStageCurl)) {
            return;
        }
        toRead(*m_velocity[0]);
        toWrite(*m_curl);
        indices = {};
        indices[kSlotVelocity] = m_velocity[0]->GetSrvIndex();
        indices[kSlotOutput] = m_curl->GetUavIndex();
        dispatch(indices);

        // 4. 浮力・渦の強調・風を足す
        if (!bind(kStageForces)) {
            return;
        }
        toRead(*m_scalars[0]);
        toRead(*m_curl);
        toWrite(*m_velocity[1]);
        indices = {};
        indices[kSlotVelocity] = m_velocity[0]->GetSrvIndex();
        indices[kSlotScalars] = m_scalars[0]->GetSrvIndex();
        indices[kSlotCurl] = m_curl->GetSrvIndex();
        indices[kSlotOutput] = m_velocity[1]->GetUavIndex();
        dispatch(indices);
        std::swap(m_velocity[0], m_velocity[1]);

        // 5. 発散を求める
        if (!bind(kStageDivergence)) {
            return;
        }
        toRead(*m_velocity[0]);
        toWrite(*m_divergence);
        indices = {};
        indices[kSlotVelocity] = m_velocity[0]->GetSrvIndex();
        indices[kSlotScalars] = m_scalars[0]->GetSrvIndex();
        indices[kSlotOutput] = m_divergence->GetUavIndex();
        dispatch(indices);

        // 6. 圧力を赤黒ガウス・ザイデルで解く（1 枚をその場で書くので、色ごとに UAV のバリアを張る）
        if (!bind(kStagePressure)) {
            return;
        }
        toRead(*m_divergence);
        toWrite(*m_pressure);
        indices = {};
        indices[kSlotDivergence] = m_divergence->GetSrvIndex();
        indices[kSlotPressure] = m_pressure->GetUavIndex();
        for (std::uint32_t iteration = 0; iteration < pressureIterations * 2; ++iteration) {
            indices[kSlotColor] = iteration % 2;
            dispatch(indices);
            tracker.UnorderedAccessBarrier(m_pressure->GetTrackedResource());
        }

        // 7. 圧力の勾配を引いて、発散の無い速度にする
        if (!bind(kStageProject)) {
            return;
        }
        toRead(*m_pressure);
        toWrite(*m_velocity[1]);
        indices = {};
        indices[kSlotVelocity] = m_velocity[0]->GetSrvIndex();
        indices[kSlotPressure] = m_pressure->GetSrvIndex();
        indices[kSlotOutput] = m_velocity[1]->GetUavIndex();
        dispatch(indices);
        std::swap(m_velocity[0], m_velocity[1]);
        toRead(*m_velocity[0]);
        tracker.Flush(context.m_commandList);
    }

    void FireVolumePass::DrawSlice(RenderContext& context, const FireVolumeItem& item) {
        PipelineStateKey key{};
        key.m_shader = m_sliceShader.get();
        key.m_shaderVersion = m_sliceShader->GetVersion();
        key.m_rasterizer = RasterizerStateType::CullNone;
        key.m_depthStencil = DepthStencilStateType::ReadOnly;
        key.m_blend = BlendStateType::AlphaBlend;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
        if (pipelineState == nullptr) {
            return; // Error は PipelineStateCache が出す
        }
        ComputeTexture& source = item.m_sliceMode == FireVolumeSliceMode::Velocity ? *m_velocity[0] : *m_scalars[0];
        FireVolumeSliceCB constants;
        constants.g_sliceBoxMin = item.m_boxMin;
        constants.g_slicePosition = std::clamp(item.m_slicePosition, 0.0f, 1.0f);
        constants.g_sliceBoxSize = GetBoxSize();
        constants.g_sliceMode = static_cast<std::uint32_t>(item.m_sliceMode);
        constants.g_sliceTextureIndex = source.GetSrvIndex();
        const std::optional<UploadAllocation> allocation = context.m_device.GetUploadRing().TryAllocate(sizeof(FireVolumeSliceCB), UploadRing::kDefaultAlignment);
        if (!allocation) {
            return; // Error は UploadRing が出す
        }
        std::memcpy(allocation->m_cpu, &constants, sizeof(constants));
        context.m_stateTracker.Transition(source.GetTrackedResource(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.m_stateTracker.Flush(context.m_commandList);
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        commandList->SetPipelineState(pipelineState);
        commandList->SetGraphicsRootConstantBufferView(kRootParameterSkyCB, allocation->m_gpu);
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        commandList->DrawInstanced(4, 1, 0, 0);
    }
} // namespace Engine
