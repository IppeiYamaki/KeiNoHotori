#include "Engine/Render/WeatherParticlePass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <utility>
#include <vector>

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
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    namespace {
        /// @brief 生む計算の資源の欄（WeatherEmitCS の WEATHER_SLOT_* と同じ並び）。
        enum EmitSlot : std::uint32_t {
            kSlotParticles,
            kSlotFreeList,
            kSlotHits,
            kSlotCount,
        };
        static_assert(kSlotCount <= kComputeIndexCount, "the weather particle shader uses more resource indices than the compute root signature has.");

        /// @brief 1 群の数（WeatherEmitCS の WEATHER_GROUP_SIZE と同じ）。
        constexpr std::uint32_t kGroupSize = 64;

        /// @brief 1 回に進める秒の上限（止まっていたフレームの後に、候補をまとめて生まない）。
        constexpr float kMaxDeltaTime = 0.1f;

        /// @brief 生む計算の定数（WeatherEmitCS の WeatherEmitBuffer と同じ並び。DX11-CB-001・002）。
        struct alignas(16) WeatherEmitCB {
            Vector3 g_weCameraPosition;
            float g_weDeltaTime = 0.0f;
            Vector3 g_weWind;
            std::uint32_t g_weSeed = 0;
            std::uint32_t g_weRainCount = 0;
            std::uint32_t g_weSnowCount = 0;
            std::uint32_t g_weAreaCount = 0;
            std::uint32_t g_weMinFree = 0;
            std::uint32_t g_weHasRainAreas = 0;
            std::uint32_t g_weHasSnowAreas = 0;
            std::uint32_t g_weEmberCount = 0;
            std::uint32_t g_weEmberSourceCount = 0;
            std::array<Vector4, WeatherParticlePass::kMaxAreas> g_weAreas;               ///< 中心の x、中心の z、半径、縁の幅
            std::array<Vector4, WeatherParticlePass::kMaxAreas> g_weAreaValues;          ///< 強さ、雪なら 1、降り始める高さの上限、0
            std::array<Vector4, WeatherParticlePass::kMaxEmberSources> g_weEmberSources; ///< 火の粉の出どころ（重心の xyz、散らす半径。w5）
            std::uint32_t g_weSprayCount = 0;                                            ///< 水しぶきの候補の数（R の水しぶき）
            std::uint32_t g_weSpraySourceCount = 0;                                      ///< 水しぶきの出どころの数
            float g_weSprayTotalRate = 0.0f;                                             ///< 出どころの毎秒の数の和（出どころを比で選ぶ）
            std::uint32_t g_weSprayPad = 0;
            std::array<Vector4, WeatherParticlePass::kMaxSpraySources> g_weSprayPositions;  ///< 出す所の xyz、広がりの cos
            std::array<Vector4, WeatherParticlePass::kMaxSpraySources> g_weSprayVelocities; ///< 飛ばす向きと速さの xyz、その出どころの毎秒の数の和
            std::array<Vector4, WeatherParticlePass::kMaxSpraySources> g_weSprayRates;      ///< 層ごとの毎秒の数（しずく、密なしぶき、泡の輪、霧）
            std::array<Vector4, WeatherParticlePass::kMaxSpraySources> g_weSprayLines;      ///< 線の半分の xyz、線か奥行きがあれば 1（r1）
            std::array<Vector4, WeatherParticlePass::kMaxSpraySources> g_weSprayDepths;     ///< 奥行きの半分の xyz（r1）、密なしぶきの大きさの倍率
        };
        static_assert(sizeof(WeatherEmitCB) == 1104 + 80 * WeatherParticlePass::kMaxSpraySources && offsetof(WeatherEmitCB, g_weAreas) == 64 &&
                offsetof(WeatherEmitCB, g_weEmberSources) == 576 && offsetof(WeatherEmitCB, g_weSprayPositions) == 1104,
            "WeatherEmitCS.hlsl's WeatherEmitBuffer must be updated together.");
        static_assert(sizeof(WeatherEmitCB) <= kMaxComputeConstantsBytes, "the weather emit constants must fit in the compute constants.");
    } // namespace

    void WeatherParticlePass::ComputeCandidateCounts(float rainIntensity, float snowIntensity, float deltaTime, float (&carry)[2], std::uint32_t& outRain,
        std::uint32_t& outSnow) {
        const float time = std::clamp(deltaTime, 0.0f, kMaxDeltaTime);
        const std::array<float, 2> rates = { std::clamp(rainIntensity, 0.0f, 1.0f) * kRainCandidatesPerSecond, std::clamp(snowIntensity, 0.0f, 1.0f) * kSnowCandidatesPerSecond };
        std::array<float, 2> wanted{};
        for (std::size_t i = 0; i < 2; ++i) {
            // 降っていない降り物は、端数も捨てる（止めた後に、端数で 1 つ生まない）
            wanted[i] = rates[i] > 0.0f ? rates[i] * time + carry[i] : 0.0f;
        }
        const float total = wanted[0] + wanted[1];
        const float scale = total > static_cast<float>(kMaxCandidatesPerFrame) ? static_cast<float>(kMaxCandidatesPerFrame) / total : 1.0f;
        std::array<std::uint32_t, 2> counts{};
        for (std::size_t i = 0; i < 2; ++i) {
            const float scaled = wanted[i] * scale;
            counts[i] = static_cast<std::uint32_t>(std::floor(scaled));
            // 上限で縮めたフレームは端数を持ち越さない（積もって次のフレームも縮むのを防ぐ）
            carry[i] = scale < 1.0f ? 0.0f : scaled - static_cast<float>(counts[i]);
        }
        outRain = counts[0];
        outSnow = counts[1];
    }

    float WeatherParticlePass::ComputeSprayFade(float distance, float boundary) {
        if (!std::isfinite(distance) || !std::isfinite(boundary) || !(boundary > 0.0f)) {
            return 0.0f;
        }
        const float width = std::min(kSprayFadeWidth, boundary * 0.25f);
        const float t = std::clamp((distance - (boundary - width)) / width, 0.0f, 1.0f);
        return 1.0f - t * t * (3.0f - 2.0f * t);
    }

    std::uint32_t WeatherParticlePass::ComputeEmberCount(float ratePerSecond, float deltaTime, float& carry) {
        return ComputeSourceCount(ratePerSecond, deltaTime, carry, kMaxEmbersPerFrame);
    }

    std::uint32_t WeatherParticlePass::ComputeSourceCount(float ratePerSecond, float deltaTime, float& carry, std::uint32_t maxPerFrame) {
        if (!(ratePerSecond > 0.0f)) {
            carry = 0.0f;
            return 0;
        }
        const float wanted = ratePerSecond * std::clamp(deltaTime, 0.0f, kMaxDeltaTime) + carry;
        if (wanted >= static_cast<float>(maxPerFrame)) {
            carry = 0.0f;
            return maxPerFrame;
        }
        const auto count = static_cast<std::uint32_t>(std::floor(wanted));
        carry = wanted - static_cast<float>(count);
        return count;
    }

    WeatherParticlePass::WeatherParticlePass(GpuParticlePass& gpuParticles) : m_gpuParticles(&gpuParticles) {}

    WeatherParticlePass::~WeatherParticlePass() { Finalize(); }

    bool WeatherParticlePass::Initialize([[maybe_unused]] GraphicsDevice& device, RenderSystem& renderSystem) {
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_emitShader = renderSystem.LoadEngineComputeShader("WeatherEmitCS");
        if (m_emitShader == nullptr) {
            Finalize(); // Error は LoadEngineComputeShader が出す
            return false;
        }
        return true;
    }

    void WeatherParticlePass::Finalize() {
        m_emitShader.reset();
        m_pipelineStates = nullptr;
    }

    void WeatherParticlePass::PrepareFrame([[maybe_unused]] const RenderFrame& frame) { ++m_frameSerial; }

    void WeatherParticlePass::Draw(RenderContext& context) {
        const WeatherParticleSettings& settings = context.m_frame.m_weatherParticles;
        if (m_emitShader == nullptr || context.m_viewFrame.m_id != RenderViewId::Main || m_lastEmitFrame == m_frameSerial || !m_gpuParticles->IsReady()) {
            return;
        }
        m_lastEmitFrame = m_frameSerial;
        if (!settings.IsActive()) {
            m_carry[0] = 0.0f;
            m_carry[1] = 0.0f;
            m_emberCarry = 0.0f;
            m_sprayCarry = 0.0f;
            return;
        }
        WeatherEmitCB constants;
        ComputeCandidateCounts(settings.m_rainIntensity, settings.m_snowIntensity, Time::GetDeltaTime(), m_carry, constants.g_weRainCount, constants.g_weSnowCount);
        // 火の粉（w5）: 出どころの毎秒の数の和から、このフレームの候補の数を決める（出どころは、生む線が乱数で 1 つ選ぶ）
        float emberRate = 0.0f;
        for (const FireEmberSource& source : settings.m_emberSources) {
            if (constants.g_weEmberSourceCount >= kMaxEmberSources) {
                break;
            }
            constants.g_weEmberSources[constants.g_weEmberSourceCount++] = Vector4(source.m_center.x, source.m_center.y, source.m_center.z, source.m_spread);
            emberRate += source.m_rate;
        }
        constants.g_weEmberCount = constants.g_weEmberSourceCount > 0 ? ComputeEmberCount(emberRate, Time::GetDeltaTime(), m_emberCarry) : 0;
        // 水しぶき（R の水しぶき）: カメラの、線への最短の距離が近い出どころから kMaxSpraySources 個。候補は、出どころを毎秒の数の比で選び、層をその出どころの比で選ぶ。
        // 線か奥行きのある出どころは、境目の手前で毎秒の数をなめらかに 0 にする（r1。点には掛けない。今までの点の絵を変えない）
        bool hasSoftSpray = false;
        if (!settings.m_spraySources.empty()) {
            const Vector3 cameraPosition = context.GetView().m_position;
            std::vector<std::pair<float, std::size_t>> order;
            order.reserve(settings.m_spraySources.size());
            for (std::size_t i = 0; i < settings.m_spraySources.size(); ++i) {
                const WaterSpraySourceData& source = settings.m_spraySources[i];
                order.emplace_back(ComputeWaterSprayLineDistance(source.m_position, source.m_halfLine, cameraPosition), i);
            }
            const std::size_t count = std::min<std::size_t>(order.size(), kMaxSpraySources);
            std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(count), order.end());
            // 選ばれなかった中で一番近い出どころの距離（全部が入れば、境目は出す距離だけ）
            float nearestLeftOut = std::numeric_limits<float>::infinity();
            for (std::size_t k = count; k < order.size(); ++k) {
                nearestLeftOut = std::min(nearestLeftOut, order[k].first);
            }
            for (std::size_t k = 0; k < count; ++k) {
                const WaterSpraySourceData& source = settings.m_spraySources[order[k].second];
                const bool hasExtent = source.HasExtent();
                const float fade = hasExtent ? ComputeSprayFade(order[k].first, std::min(source.m_maxDistance, nearestLeftOut)) : 1.0f;
                const std::array<float, 4> rates = { source.m_rates[0] * fade, source.m_rates[1] * fade, source.m_rates[2] * fade, source.m_rates[3] * fade };
                const float total = rates[0] + rates[1] + rates[2] + rates[3];
                if (hasExtent && !(total > 0.0f)) {
                    continue; // 境目まで薄くなった線（選ぶ比に入れない）
                }
                const std::uint32_t index = constants.g_weSpraySourceCount++;
                constants.g_weSprayPositions[index] = Vector4(source.m_position.x, source.m_position.y, source.m_position.z, source.m_spreadCos);
                constants.g_weSprayVelocities[index] = Vector4(source.m_velocity.x, source.m_velocity.y, source.m_velocity.z, total);
                constants.g_weSprayRates[index] = Vector4(rates[0], rates[1], rates[2], rates[3]);
                constants.g_weSprayLines[index] = Vector4(source.m_halfLine.x, source.m_halfLine.y, source.m_halfLine.z, hasExtent ? 1.0f : 0.0f);
                constants.g_weSprayDepths[index] = Vector4(source.m_halfDepth.x, source.m_halfDepth.y, source.m_halfDepth.z, source.m_cloudSizeScale);
                constants.g_weSprayTotalRate += total;
                hasSoftSpray = hasSoftSpray || rates[1] > 0.0f || rates[2] > 0.0f || rates[3] > 0.0f;
            }
        }
        constants.g_weSprayCount = ComputeSourceCount(constants.g_weSprayTotalRate, Time::GetDeltaTime(), m_sprayCarry, kMaxSprayPerFrame);
        const std::uint32_t candidateCount = constants.g_weRainCount + constants.g_weSnowCount + constants.g_weEmberCount + constants.g_weSprayCount;
        if (candidateCount == 0) {
            return;
        }
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreateCompute(*m_emitShader);
        if (pipelineState == nullptr) {
            return; // Error は PipelineStateCache が出す
        }
        constants.g_weCameraPosition = context.GetView().m_position;
        constants.g_weDeltaTime = std::clamp(Time::GetDeltaTime(), 0.0f, kMaxDeltaTime);
        constants.g_weWind = settings.m_wind;
        constants.g_weSeed = ++m_seed;
        constants.g_weMinFree = kMinFreeParticles;
        for (const WeatherParticleArea& area : settings.m_areas) {
            if (constants.g_weAreaCount >= kMaxAreas) {
                break;
            }
            const std::uint32_t index = constants.g_weAreaCount++;
            constants.g_weAreas[index] = Vector4(area.m_centerX, area.m_centerZ, area.m_radius, area.m_edgeWidth);
            constants.g_weAreaValues[index] = Vector4(area.m_intensity, area.m_isSnow ? 1.0f : 0.0f, area.m_ceilingHeight, 0.0f);
            (area.m_isSnow ? constants.g_weHasSnowAreas : constants.g_weHasRainAreas) = 1;
        }
        const GpuMarkerScope marker(context.m_device, context.m_commandList, L"WeatherEmit");
        if (!context.BindComputePipeline(pipelineState) || !context.SetComputeConstants(std::as_bytes(std::span<const WeatherEmitCB>(&constants, 1)))) {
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
        context.DispatchCompute((candidateCount + kGroupSize - 1) / kGroupSize, 1, 1);
        if (hasSoftSpray && constants.g_weSprayCount > 0) {
            m_gpuParticles->MarkSoftEmitted(); // 霧・密なしぶき・泡の輪は、2 回目の描画で描く
        }
        else {
            m_gpuParticles->MarkEmitted();
        }
        // 区切りの終わりにバッファを COMMON へ戻す（GpuBuffer の決まり。次の GpuParticlePass が UAV へ移して進める）
        for (GpuBuffer* buffer : { &particles, &freeList, &hits }) {
            tracker.Transition(buffer->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        }
        tracker.Flush(context.m_commandList);
    }
} // namespace Engine
