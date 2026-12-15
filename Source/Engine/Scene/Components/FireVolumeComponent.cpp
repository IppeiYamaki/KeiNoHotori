#include "Engine/Scene/Components/FireVolumeComponent.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

#include "Engine/Render/FireVolumeItem.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Scene/Transform.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace Engine {
    namespace {
        /// @brief Component ごとの番号の元（パスが、格子の持ち主が替わったことを知るため）。
        std::atomic<std::uint64_t> g_nextFireVolumeId{ 1 };
    } // namespace

    FireVolumeComponent::FireVolumeComponent() : m_volumeId(g_nextFireVolumeId.fetch_add(1, std::memory_order_relaxed)) {}

    void FireVolumeComponent::SetSliceMode([[maybe_unused]] FireVolumeSliceMode mode) {
#if ENGINE_DEBUG_TOOLS
        m_sliceMode = mode;
#endif
    }

    void FireVolumeComponent::Update(float deltaTime) {
        const float stepSeconds = GetFireVolumeStepSeconds(m_settings);
        const std::uint32_t maxSteps = GetFireVolumeMaxStepsPerFrame(m_settings);
        m_stepCount = m_clock.Advance(deltaTime, stepSeconds, maxSteps);
        if (m_stepCount > 0) {
            ++m_stepSerial;
        }
        // 火の粉はフレームごとに進める（刻みが 30 回/秒でも、粒がかくつかないように）。重いフレームは、計算と同じく最大の刻みの分で切る
        ++m_frameSerial;
        m_frameSeconds = std::isfinite(deltaTime) && deltaTime > 0.0f ? std::min(deltaTime, stepSeconds * static_cast<float>(maxSteps)) : 0.0f;
    }

    void FireVolumeComponent::Submit(RenderQueue& queue) const {
        FireVolumeItem item;
        const Vector3 position = GetTransform().GetWorldPosition();
        item.m_boxMin = Vector3(position.x - static_cast<float>(kFireVolumeGridX) * kFireVolumeCellSize * 0.5f, position.y,
            position.z - static_cast<float>(kFireVolumeGridZ) * kFireVolumeCellSize * 0.5f);
        item.m_settings = m_settings;
        item.m_render = m_renderSettings;
        item.m_volumeId = m_volumeId;
        item.m_stepSerial = m_stepSerial;
        item.m_stepCount = m_stepCount;
        item.m_time = m_clock.GetTime();
        item.m_stepBlend = m_clock.GetBlend(GetFireVolumeStepSeconds(m_settings));
        item.m_frameSerial = m_frameSerial;
        item.m_frameSeconds = m_frameSeconds;
        item.m_sliceMode = m_sliceMode;
        item.m_slicePosition = m_slicePosition;
        item.m_heatFeedback = m_heatFeedback;
        queue.SubmitFireVolume(item);
    }

#if ENGINE_DEBUG_TOOLS
    void FireVolumeComponent::OnDebugGui(IDebugGui& gui) {
        const DebugLanguage language = gui.GetLanguage();
        // 描く値（F3 で動画の絵と並べて合わせる）
        (void)gui.Edit(SelectDebugText(language, "明るさ###Brightness", "Brightness"), m_renderSettings.m_brightness, 0.05f, 0.0f, 100.0f);
        (void)gui.Edit(SelectDebugText(language, "光り始める温度###Temperature min", "Temperature min"), m_renderSettings.m_temperatureMin, 0.01f, 0.0f, 10.0f);
        (void)gui.Edit(SelectDebugText(language, "いちばん熱い色の温度###Temperature max", "Temperature max"), m_renderSettings.m_temperatureMax, 0.01f, 0.0f, 10.0f);
        (void)gui.Edit(SelectDebugText(language, "芯の伸び###Core boost", "Core boost"), m_renderSettings.m_coreBoost, 0.05f, 0.0f, 20.0f);
        (void)gui.Edit(SelectDebugText(language, "煙の濃さ###Smoke density", "Smoke density"), m_renderSettings.m_smokeDensity, 0.05f, 0.0f, 50.0f);
        (void)gui.Edit(SelectDebugText(language, "煙の照り返し###Smoke glow", "Smoke glow"), m_renderSettings.m_smokeGlow, 0.01f, 0.0f, 10.0f);
        (void)gui.Edit(SelectDebugText(language, "火の粉の明るさ###Spark brightness", "Spark brightness"), m_renderSettings.m_sparkBrightness, 0.1f, 0.0f, 100.0f);
        // 重さの値（2026-12-10。既定は軽い側。「元の値に戻す」で前の重い値にして比べられる）
        gui.ShowText(SelectDebugText(language, "重さ", "Cost"));
        (void)gui.Edit(SelectDebugText(language, "計算の回数（1 秒）###Steps per second", "Steps per second"), m_settings.m_stepsPerSecond, 1.0f,
            kFireVolumeMinStepsPerSecond, kFireVolumeMaxStepsPerSecond);
        const auto editCount = [&gui](const char* label, std::uint32_t& value, std::uint32_t minimum, std::uint32_t maximum) {
            float shown = static_cast<float>(value);
            if (gui.Edit(label, shown, 1.0f, static_cast<float>(minimum), static_cast<float>(maximum))) {
                value = std::clamp(static_cast<std::uint32_t>(std::lround(std::max(shown, 0.0f))), minimum, maximum);
            }
        };
        editCount(SelectDebugText(language, "1 フレームの最大の計算###Max steps per frame", "Max steps per frame"), m_settings.m_maxStepsPerFrame, 1u,
            kFireVolumeMaxStepsPerFrameLimit);
        editCount(SelectDebugText(language, "圧力の繰り返し###Pressure iterations", "Pressure iterations"), m_settings.m_pressureIterations, 1u,
            kFireVolumeMaxPressureIterations);
        (void)gui.Edit(SelectDebugText(language, "計算の間を混ぜて描く###Blend steps", "Blend between steps"), m_settings.m_isStepBlended);
        editCount(SelectDebugText(language, "歩数###March steps", "March steps"), m_renderSettings.m_marchSteps, kFireVolumeMinMarchSteps, kFireVolumeMaxMarchSteps);
        (void)gui.Edit(SelectDebugText(language, "青いノイズでずらす###Blue noise jitter", "Blue noise jitter"), m_renderSettings.m_isBlueNoiseJitter);
        if (gui.Button(SelectDebugText(language, "軽い既定に戻す###Light defaults", "Light defaults"))) {
            const FireVolumeSettings defaults;
            m_settings.m_stepsPerSecond = defaults.m_stepsPerSecond;
            m_settings.m_maxStepsPerFrame = defaults.m_maxStepsPerFrame;
            m_settings.m_pressureIterations = defaults.m_pressureIterations;
            m_settings.m_isStepBlended = defaults.m_isStepBlended;
            m_renderSettings.m_marchSteps = kFireVolumeDefaultMarchSteps;
            m_renderSettings.m_isBlueNoiseJitter = true;
        }
        if (gui.Button(SelectDebugText(language, "元の値に戻す（重い）###Original cost", "Original cost (heavy)"))) {
            SetFireVolumeOriginalCost(m_settings);
            m_renderSettings.m_marchSteps = kFireVolumeOriginalMarchSteps;
            m_renderSettings.m_isBlueNoiseJitter = false;
        }
        const std::array<const char*, 3> items = { SelectDebugText(language, "なし", "None"), SelectDebugText(language, "温度", "Temperature"),
            SelectDebugText(language, "速度", "Velocity") };
        int mode = static_cast<int>(m_sliceMode);
        if (gui.EditChoice(SelectDebugText(language, "断面###Slice", "Slice"), mode, items)) {
            m_sliceMode = static_cast<FireVolumeSliceMode>(mode);
        }
        (void)gui.Edit(SelectDebugText(language, "断面の位置###Slice position", "Slice position"), m_slicePosition, 0.005f, 0.0f, 1.0f);
    }
#endif
} // namespace Engine
