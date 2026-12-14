#include "Engine/Scene/Components/FireVolumeComponent.h"

#include <array>
#include <atomic>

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
        m_stepCount = m_clock.Advance(deltaTime);
        if (m_stepCount > 0) {
            ++m_stepSerial;
        }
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
