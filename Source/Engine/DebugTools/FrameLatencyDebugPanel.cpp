#include "Engine/DebugTools/FrameLatencyDebugPanel.h"

#if ENGINE_DEBUG_TOOLS
#include <cstdint>

#include "ThirdParty/imgui/imgui.h"

#include "Engine/Core/FrameLatencyMeter.h"
#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    namespace {
        /// @brief 窓の ID（### の後ろ。FW12-DBG-002）。既定の配置の登録にも使う。
        constexpr const char* kWindowId = "Frame latency";

        /// @brief 測りの 1 行（平均と最大）。
        void ShowStatRow(const char* label, const RollingTimingStat& stat) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(label);
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", stat.GetAverage());
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", stat.GetMax());
        }
    } // namespace

    FrameLatencyDebugPanel::FrameLatencyDebugPanel(DebugImGuiSystem& imGuiSystem, GraphicsDevice& device, FrameLatencyMeter& meter)
        : m_imGuiSystem(&imGuiSystem), m_device(&device), m_meter(&meter) {
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::Bottom);
    }

    void FrameLatencyDebugPanel::Show() {
        if (!m_isEnabled) {
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        bool isOpen = true;
        if (ImGui::Begin(SelectDebugText(language, "フレームの流れ###Frame latency", "Frame latency###Frame latency"), &isOpen)) {
            const bool isWaitable = m_device->IsFrameLatencyWaitable();
            ImGui::Text("%s: %s", SelectDebugText(language, "フレーム待機（待てるスワップチェーン）", "Frame latency wait (waitable swap chain)"),
                isWaitable ? SelectDebugText(language, "あり", "on") : SelectDebugText(language, "なし", "off"));
            ImGui::TextDisabled("%s", SelectDebugText(language, "有無は settings.json の graphics.frameLatencyWaitable（次の起動から効く）",
                "Set graphics.frameLatencyWaitable in settings.json (takes effect on the next start)"));
            if (isWaitable) {
                int maxFrameLatency = static_cast<int>(m_device->GetMaxFrameLatency());
                if (ImGui::SliderInt(SelectDebugText(language, "最大の先行フレーム数", "Max frame latency"), &maxFrameLatency, 1, static_cast<int>(GraphicsDevice::kFrameCount))) {
                    if (m_device->SetMaxFrameLatency(static_cast<std::uint32_t>(maxFrameLatency))) {
                        m_meter->Reset(); // 前の値と混ぜない
                    }
                }
            }
            ImGui::Text("VSync: %s", m_device->IsVSyncEnabled() ? SelectDebugText(language, "あり", "on") : SelectDebugText(language, "なし", "off"));

            constexpr ImGuiTableFlags kTableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp;
            if (ImGui::BeginTable("##Latency", 3, kTableFlags)) {
                ImGui::TableSetupColumn(SelectDebugText(language, "測り（ms）", "Measure (ms)"));
                ImGui::TableSetupColumn(SelectDebugText(language, "平均", "Average"));
                ImGui::TableSetupColumn(SelectDebugText(language, "最大", "Max"));
                ImGui::TableHeadersRow();
                ShowStatRow(SelectDebugText(language, "待機で待った時間", "Waited on the swap chain"), m_meter->GetWait());
                ShowStatRow(SelectDebugText(language, "フェンスで待った時間", "Waited on the fence"), m_meter->GetFenceWait());
                ShowStatRow(SelectDebugText(language, "入力から表示までの遅れ", "Input to display latency"), m_meter->GetLatency());
                ImGui::EndTable();
            }
            const char* source = SelectDebugText(language, "まだ無い", "none yet");
            switch (m_meter->GetSource()) {
            case FrameLatencySource::DisplayedDxgi:
                source = SelectDebugText(language, "画面に出た時刻（DXGI の SyncQPCTime）", "display time (DXGI SyncQPCTime)");
                break;
            case FrameLatencySource::GpuCompletion:
                source = SelectDebugText(language, "GPU が済んだ時刻（DXGI の値が無いときの代わり。画面に出るまでは入らない）",
                    "GPU completion (fallback without DXGI statistics; excludes scan-out)");
                break;
            case FrameLatencySource::None:
                break;
            }
            ImGui::TextWrapped("%s: %s", SelectDebugText(language, "遅れの元", "Latency source"), source);
            ImGui::Text("%s: %llu", SelectDebugText(language, "上限で抜けた待機", "Waits that timed out"), static_cast<unsigned long long>(m_meter->GetTimeoutCount()));
            if (ImGui::Button(SelectDebugText(language, "測りを消す", "Reset measurements"))) {
                m_meter->Reset();
            }
        }
        ImGui::End();
        if (!isOpen) {
            m_isEnabled = false;
        }
    }
} // namespace Engine
#endif
