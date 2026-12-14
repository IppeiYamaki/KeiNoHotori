#include "Game/River/RiverWaterSimulation.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <span>

#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/Water/WaterHeightField.h"
#include "Engine/Scene/Components/WaterSurface.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Utility/Logger.h"

namespace {
    /// @brief 答え合わせを頼む環境変数。
    constexpr const char* kCheckVariable = "G01_WATER_CHECK";

    [[nodiscard]] bool IsCheckRequested() {
        char* value = nullptr;
        std::size_t length = 0;
        const bool isSet = _dupenv_s(&value, &length, kCheckVariable) == 0 && value != nullptr;
        std::free(value);
        return isSet;
    }
} // namespace

void RiverWaterSimulation::Setup(const ValleyData& data, const std::filesystem::path& settledPath) {
    if (!m_initial.Create(data)) {
        ENGINE_LOG_WARN("RiverWaterSimulation could not make the water grid. The water does not move.");
        return;
    }
    if (settledPath.empty()) {
        return;
    }
    // 落ち着いた水（②）: 谷から作った水の照らし値が、焼いた時の値と合えば、その水から始める（遊び始めから落ち着いた川にする）
    std::ifstream file(settledPath, std::ios::binary);
    const std::vector<std::uint8_t> bytes = file ? std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()) : std::vector<std::uint8_t>{};
    if (bytes.empty()) {
        ENGINE_LOG_WARN(std::format("RiverWaterSimulation could not read the settled water ({}). The water starts from the valley data.", settledPath.string()));
        return;
    }
    if (!m_initial.LoadSettled(bytes, m_initial.ComputeStateKey())) {
        ENGINE_LOG_WARN(std::format("RiverWaterSimulation found that the settled water ({}) does not match the valley. Bake it again. The water starts from the valley data.",
            settledPath.string()));
        return;
    }
    ENGINE_LOG_INFO(std::format("RiverWaterSimulation started from the settled water ({:.1f} m3).", m_initial.ComputeVolume()));
}

void RiverWaterSimulation::OnStart() {
    if (m_initial.GetDepth().empty()) {
        return;
    }
    m_shader = GetServices().GetAssetManager().LoadComputeShader("River/RiverShallowWaterCS.hlsl");
    if (m_shader == nullptr) {
        return; // Error は LoadComputeShader が出す
    }
    const std::size_t count = m_initial.GetDepth().size();
    std::vector<float> state(count * 4, 0.0f);
    std::vector<float> fixedCells(count * 2, 0.0f);
    for (std::size_t i = 0; i < count; ++i) {
        state[i * 4] = m_initial.GetDepth()[i];
        state[i * 4 + 1] = m_initial.GetMomentumX()[i];
        state[i * 4 + 2] = m_initial.GetMomentumZ()[i];
        fixedCells[i * 2] = m_initial.GetBed()[i];
        fixedCells[i * 2 + 1] = m_initial.GetSource()[i];
    }
    Engine::GpuCompute& compute = GetServices().GetGpuCompute();
    Engine::GpuBufferDesc desc;
    desc.m_kind = Engine::GpuBufferKind::Structured;
    desc.m_elementSize = sizeof(float) * 4;
    desc.m_elementCount = static_cast<std::uint32_t>(count);
    desc.m_isUnorderedAccess = true;
    for (std::size_t i = 0; i < m_states.size(); ++i) {
        desc.m_name = i == 0 ? L"RiverWaterStateA" : L"RiverWaterStateB";
        m_states[i] = compute.CreateBuffer(desc, std::as_bytes(std::span<const float>(state)));
    }
    desc.m_elementSize = sizeof(float) * 2;
    desc.m_isUnorderedAccess = false;
    desc.m_name = L"RiverWaterFixed";
    m_fixed = compute.CreateBuffer(desc, std::as_bytes(std::span<const float>(fixedCells)));
    // 水面の点（初めの値から。1 歩目からは計算が書く。ws2）
    std::vector<Engine::WaterSample> samples(count);
    for (std::size_t i = 0; i < count; ++i) {
        const float depth = m_initial.GetDepth()[i];
        samples[i].m_surfaceHeight = m_initial.GetBed()[i] + depth;
        samples[i].m_depth = depth > RiverShallowWater::kDryDepth ? depth : 0.0f;
    }
    desc.m_elementSize = sizeof(Engine::WaterSample);
    desc.m_isUnorderedAccess = true;
    desc.m_name = L"RiverWaterSurfaceSamples";
    m_surfaceSamples = compute.CreateBuffer(desc, std::as_bytes(std::span<const Engine::WaterSample>(samples)));
    if (m_states[0] == nullptr || m_states[1] == nullptr || m_fixed == nullptr || m_surfaceSamples == nullptr) {
        m_shader.reset(); // Error は GpuBuffer が出す
        return;
    }
    // 水面に点を渡す（ws2）
    if (Engine::GameObject* const water = GetScene().Resolve(m_waterSurface)) {
        if (Engine::WaterSurface* const surface = water->FindComponent<Engine::WaterSurface>()) {
            surface->SetGpuSamples(m_surfaceSamples->GetSrvIndex());
        }
    }
    if (IsCheckRequested()) {
        m_check = std::make_unique<RiverShallowWater>(m_initial);
        ENGINE_LOG_INFO(std::format("Water check: started ({}x{} cells, {} steps of {} s).", m_initial.GetCellsX(), m_initial.GetCellsZ(), kCheckSteps, kTimeStep));
    }
}

bool RiverWaterSimulation::DispatchStep(float timeStep) {
    RiverShallowWaterCB constants;
    constants.g_waterWidth = m_initial.GetCellsX();
    constants.g_waterHeight = m_initial.GetCellsZ();
    constants.g_waterCellSize = m_initial.GetCellSize();
    constants.g_waterTimeStep = timeStep;
    Engine::GpuComputeDispatch dispatch;
    dispatch.m_shader = m_shader;
    dispatch.m_constants.resize(sizeof(RiverShallowWaterCB));
    std::memcpy(dispatch.m_constants.data(), &constants, sizeof(RiverShallowWaterCB));
    const std::uint32_t next = 1 - m_current;
    dispatch.m_indices[0] = m_states[m_current]->GetSrvIndex();
    dispatch.m_indices[1] = m_fixed->GetSrvIndex();
    dispatch.m_indices[2] = m_states[next]->GetUavIndex();
    dispatch.m_indices[3] = m_surfaceSamples->GetUavIndex();
    dispatch.m_readBuffers = { m_states[m_current], m_fixed };
    dispatch.m_writeBuffers = { m_states[next], m_surfaceSamples };
    dispatch.m_groupCountX = (constants.g_waterWidth + kRiverShallowWaterGroupSize - 1) / kRiverShallowWaterGroupSize;
    dispatch.m_groupCountY = (constants.g_waterHeight + kRiverShallowWaterGroupSize - 1) / kRiverShallowWaterGroupSize;
    if (!GetServices().GetGpuCompute().Dispatch(std::move(dispatch))) {
        return false; // Error か Warn は GpuCompute が出す
    }
    m_current = next;
    return true;
}

void RiverWaterSimulation::Update(float deltaTime) {
    if (m_shader == nullptr) {
        return;
    }
    if (m_check != nullptr) {
        UpdateCheck();
        return;
    }
    // 毎フレーム、そのフレームの時間ぶん進める（長いフレームは切る。ゆっくり流れる）
    const float frameSeconds = std::min(std::max(deltaTime, 0.0f), kTimeStep * static_cast<float>(kMaxStepsPerFrame));
    const std::uint32_t steps = ComputeStepCount(frameSeconds);
    for (std::uint32_t i = 0; i < steps; ++i) {
        if (!DispatchStep(frameSeconds / static_cast<float>(steps))) {
            break;
        }
    }
    UpdateReadback(deltaTime);
}

void RiverWaterSimulation::UpdateReadback(float deltaTime) {
    Engine::GpuCompute& compute = GetServices().GetGpuCompute();
    if (m_isReadbackPending) {
        m_readbackBytes.resize(m_initial.GetDepth().size() * 4);
        const Engine::GpuReadbackStatus status = compute.PollReadback(m_readback, std::as_writable_bytes(std::span<float>(m_readbackBytes)));
        if (status == Engine::GpuReadbackStatus::Pending) {
            return;
        }
        m_isReadbackPending = false;
        if (status == Engine::GpuReadbackStatus::Ready) {
            if (!m_hasLive) {
                m_live = m_initial;
            }
            m_hasLive = m_live.ApplyPackedState(m_readbackBytes);
        }
    }
    m_readbackTimer += std::max(deltaTime, 0.0f);
    if (m_readbackTimer >= kReadbackInterval) {
        m_readbackTimer = 0.0f;
        m_readback = compute.RequestReadback(m_states[m_current]);
        m_isReadbackPending = true;
    }
}

void RiverWaterSimulation::UpdateCheck() {
    if (m_isCheckDone) {
        return;
    }
    // GPU と CPU を同じ刻みで進める（1 フレームに kMaxStepsPerFrame 歩）
    if (m_checkStepsDone < kCheckSteps) {
        for (std::uint32_t i = 0; i < kMaxStepsPerFrame && m_checkStepsDone < kCheckSteps; ++i) {
            if (!DispatchStep(kTimeStep)) {
                return;
            }
            m_check->Step(kTimeStep);
            ++m_checkStepsDone;
        }
        if (m_checkStepsDone == kCheckSteps) {
            m_checkReadback = GetServices().GetGpuCompute().RequestReadback(m_states[m_current]);
        }
        return;
    }
    const std::size_t count = m_check->GetDepth().size();
    std::vector<float> gpu(count * 4);
    const Engine::GpuReadbackStatus status = GetServices().GetGpuCompute().PollReadback(m_checkReadback, std::as_writable_bytes(std::span<float>(gpu)));
    if (status == Engine::GpuReadbackStatus::Pending) {
        return;
    }
    m_isCheckDone = true;
    if (status != Engine::GpuReadbackStatus::Ready) {
        ENGINE_LOG_WARN("Water check: the readback was lost.");
        return;
    }
    float depthDiff = 0.0f;
    float momentumDiff = 0.0f;
    double gpuVolume = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        depthDiff = std::max(depthDiff, std::abs(gpu[i * 4] - m_check->GetDepth()[i]));
        momentumDiff = std::max({ momentumDiff, std::abs(gpu[i * 4 + 1] - m_check->GetMomentumX()[i]), std::abs(gpu[i * 4 + 2] - m_check->GetMomentumZ()[i]) });
        gpuVolume += gpu[i * 4];
    }
    gpuVolume *= static_cast<double>(m_check->GetCellSize()) * m_check->GetCellSize();
    ENGINE_LOG_INFO(std::format("Water check: {} steps. max depth diff {:.6f} m, max momentum diff {:.6f} m2/s, volume GPU {:.1f} / CPU {:.1f} m3.", kCheckSteps,
        depthDiff, momentumDiff, gpuVolume, m_check->ComputeVolume()));
}
