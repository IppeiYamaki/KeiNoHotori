#include "Engine/DebugTools/WetnessDebugWindow.h"

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <cstdint>
#include <string>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Render/GpuParticleHits.h"
#include "Engine/Scene/Components/Wetness.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/WeatherSystem.h"
#include "Engine/Scene/WetnessSystem.h"
#include "Engine/Utility/DebugLanguage.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    WetnessDebugWindow::WetnessDebugWindow(DebugImGuiSystem& imGuiSystem) : m_imGuiSystem(&imGuiSystem) {
        // 既定の配置では見る物のタブ（ログと同じ節。入力の様子と同じ）
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::Bottom);
    }

    void WetnessDebugWindow::SetEnabled(bool isEnabled) {
        m_isFocusRequested = isEnabled && !m_isEnabled;
        m_isEnabled = isEnabled;
    }

    void WetnessDebugWindow::Show(Scene* scene) {
        if (!m_isEnabled) {
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        if (m_isFocusRequested) {
            ImGui::SetNextWindowFocus();
            m_isFocusRequested = false;
        }
        const std::string title = std::string(SelectDebugText(language, "濡れ", "Wetness")) + "###" + kWindowId;
        if (ImGui::Begin(title.c_str(), &m_isEnabled)) {
            if (scene == nullptr) {
                ImGui::TextDisabled("%s", SelectDebugText(language, "場面が無い", "No scene"));
                ImGui::End();
                return;
            }
            // 天気（天気の見た目の w1）: 天気の値を直に書く。天気の雨を書くと、毎フレーム下の雨の強さへ渡る（下の雨のつまみは、その後は天気の値に戻る）
            WeatherSystem& weather = scene->GetWeather();
            ImGui::SeparatorText(SelectDebugText(language, "天気###Weather", "Weather"));
            float weatherRain = weather.GetRainIntensity();
            if (ImGui::SliderFloat(SelectDebugText(language, "天気の雨###WeatherRain", "Weather rain"), &weatherRain, 0.0f, 1.0f, "%.2f")) {
                weather.SetRainIntensity(weatherRain);
            }
            ImGui::SetItemTooltip("%s", SelectDebugText(language, "WeatherSystem::SetRainIntensity。一度書くと、毎フレーム濡れの仕組みの雨の強さと雨の降る場所へ渡る", "WeatherSystem::SetRainIntensity. Once written, it is passed to the wetness rain and rain areas every frame"));
            float weatherSnow = weather.GetSnowIntensity();
            if (ImGui::SliderFloat(SelectDebugText(language, "天気の雪###WeatherSnow", "Weather snow"), &weatherSnow, 0.0f, 1.0f, "%.2f")) {
                weather.SetSnowIntensity(weatherSnow);
            }
            float fogDensity = weather.GetFogDensity();
            if (ImGui::SliderFloat(SelectDebugText(language, "高さの霧の濃さ###FogDensity", "Height fog density"), &fogDensity, 0.0f, 0.2f, "%.3f")) {
                weather.SetFogDensity(fogDensity);
            }
            ImGui::Text("%s %.2f m/s", SelectDebugText(language, "風", "Wind"), static_cast<double>(weather.GetWindStrength()));
            ImGui::Text("%s %zu / %zu", SelectDebugText(language, "降る場所", "Areas"), weather.GetAreaCount(), WeatherSystem::kMaxAreas);
            WetnessSystem& system = scene->GetWetness();
            ImGui::SeparatorText(SelectDebugText(language, "濡れ###WetnessValues", "Wetness"));
            // 雨の強さ（Scene の値を直に書く。天気か Game が書く値を、ここで試せる。Scene を読み直すと 0 に戻る）
            float rain = system.GetRainIntensity();
            if (ImGui::SliderFloat(SelectDebugText(language, "雨の強さ###Rain", "Rain"), &rain, 0.0f, 1.0f, "%.2f")) {
                system.SetRainIntensity(rain);
            }
            ImGui::SetItemTooltip("%s", SelectDebugText(language, "WetnessSystem::SetRainIntensity。雨の当たる Wetness と地形が、この強さで濡れる（雨よけの箱の中は濡れない）",
                                                         "WetnessSystem::SetRainIntensity. Wetness components and terrain under the sky get wet at this rate (not inside rain shelters)"));
            // 数
            ImGui::SeparatorText(SelectDebugText(language, "数###Counts", "Counts"));
            std::size_t flowCount = 0;
            std::uint64_t flowVertexCount = 0;
            for (const Wetness* wetness : system.GetWetnesses()) {
                if (wetness->IsFlowEnabled()) {
                    ++flowCount;
                    if (const Mesh* mesh = wetness->FindFlowMesh(); mesh != nullptr) {
                        flowVertexCount += mesh->GetVertexCount();
                    }
                }
            }
            ImGui::Text("%s: %zu", SelectDebugText(language, "動いている Wetness", "Active Wetness"), system.GetWetnessCount());
            ImGui::Text("%s: %zu", SelectDebugText(language, "濡らす箱と雨よけの箱", "Wetness volumes"), system.GetVolumeCount());
            ImGui::Text("%s: %zu", SelectDebugText(language, "水面の口", "Water surfaces"), system.GetWaterSurfaceCount());
            ImGui::Text("%s: %zu（%s %llu）", SelectDebugText(language, "流れが on の物", "Flow objects"), flowCount, SelectDebugText(language, "頂点", "vertices"),
                static_cast<unsigned long long>(flowVertexCount));
            // GPU の粒（GpuParticlePass が読み戻すたびに書く値）
            ImGui::SeparatorText(SelectDebugText(language, "滴の粒###Drip particles", "Drip particles"));
            const GpuParticleHitFeedback& feedback = *system.GetDripHitFeedback();
            ImGui::Text("%s: %u / %u", SelectDebugText(language, "生きている粒", "Live particles"), feedback.m_liveCount, kGpuParticleCapacity);
            ImGui::Text("%s: %llu", SelectDebugText(language, "当たった滴（合計）", "Drip hits (total)"), static_cast<unsigned long long>(feedback.m_totalHitCount));
            ImGui::Text("%s: %llu", SelectDebugText(language, "空きが無くて生めなかった粒（合計）", "Particles not emitted (pool full, total)"),
                static_cast<unsigned long long>(feedback.m_emitFailureCount));
            ImGui::TextDisabled("%s", SelectDebugText(language, "GPU の時間は「プロファイラー」の窓（WetnessFlowPass、GpuParticlePass の行）",
                                                         "GPU times are in the Profiler window (WetnessFlowPass and GpuParticlePass rows)"));
        }
        ImGui::End();
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
