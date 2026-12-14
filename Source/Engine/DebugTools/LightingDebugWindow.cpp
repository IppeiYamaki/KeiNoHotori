#include "Engine/DebugTools/LightingDebugWindow.h"

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <cstring>
#include <string>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/Render/AutoExposure.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/DebugLanguage.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    LightingDebugWindow::LightingDebugWindow(DebugImGuiSystem& imGuiSystem, RenderSystem& renderSystem) : m_imGuiSystem(&imGuiSystem), m_renderSystem(&renderSystem) {
        // 既定の配置ではインスペクターの隣のタブ
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::RightTop);
    }

    void LightingDebugWindow::SetEnabled(bool isEnabled) {
        m_isFocusRequested = isEnabled && !m_isEnabled;
        m_isEnabled = isEnabled;
    }

    void LightingDebugWindow::Show() {
        if (!m_isEnabled) {
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        if (m_isFocusRequested) {
            ImGui::SetNextWindowFocus();
            m_isFocusRequested = false;
        }
        const std::string title = std::string(SelectDebugText(language, "光", "Lighting")) + "###" + kWindowId;
        if (!ImGui::Begin(title.c_str(), &m_isEnabled)) {
            ImGui::End();
            return;
        }
        RenderSystem& renderSystem = *m_renderSystem;
        ImGui::SeparatorText(SelectDebugText(language, "点光源とスポット###Punctual lights", "Punctual lights"));
        bool isLightClusteringEnabled = renderSystem.IsLightClusteringEnabled();
        if (ImGui::Checkbox(SelectDebugText(language, "光の箱を使う（外すと、見えている光を全部回す）###Use light clusters (off: loop over all visible lights)",
                                "Use light clusters (off: loop over all visible lights)"),
                &isLightClusteringEnabled)) {
            renderSystem.SetLightClusteringEnabled(isLightClusteringEnabled);
        }
        ImGui::TextDisabled("%s", SelectDebugText(language, "光の数を色で見るのは、Game と Scene の窓の「表示」の一覧の「光の数」（画素が回す光の数。黒 0、青 1、緑 4、黄 8、橙 16、赤 32 以上）",
                                      "To see the light count, pick Light count in the View list of the Game or Scene window (lights looped per pixel: black 0, blue 1, green 4, yellow 8, orange 16, red 32 or more)"));
        constexpr ImGuiTableFlags kTableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit;
        if (ImGui::BeginTable("##PunctualLightStats", 3, kTableFlags)) {
            ImGui::TableSetupColumn(SelectDebugText(language, "数###Count", "Count"));
            ImGui::TableSetupColumn("Game");
            ImGui::TableSetupColumn("Scene");
            ImGui::TableHeadersRow();
            const PunctualLightStats& game = renderSystem.GetPunctualLightStats(RenderViewId::Main);
            const PunctualLightStats& scene = renderSystem.GetPunctualLightStats(RenderViewId::Editor);
            const auto showRow = [](const char* label, std::uint32_t gameValue, std::uint32_t sceneValue) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(label);
                ImGui::TableNextColumn();
                ImGui::Text("%u", static_cast<unsigned int>(gameValue));
                ImGui::TableNextColumn();
                ImGui::Text("%u", static_cast<unsigned int>(sceneValue));
            };
            showRow(SelectDebugText(language, "場面の光", "Lights in the scene"), game.m_sceneCount, scene.m_sceneCount);
            showRow(SelectDebugText(language, "見えている光", "Visible lights"), game.m_visibleCount, scene.m_visibleCount);
            showRow(SelectDebugText(language, "視錐台の外で外した", "Outside the frustum"), game.m_outsideCount, scene.m_outsideCount);
            showRow(SelectDebugText(language, "遠くて外した", "Faded out by distance"), game.m_fadedOutCount, scene.m_fadedOutCount);
            showRow(SelectDebugText(language, "値が使えなくて外した", "Unusable values"), game.m_unusableCount, scene.m_unusableCount);
            showRow(SelectDebugText(language, "上限を超えて外した", "Over the visible limit"), game.m_overLimitCount, scene.m_overLimitCount);
            showRow(SelectDebugText(language, "箱を使っている（1 = はい。光が少ない視点は使わない）", "Clustered (1 = yes; views with few lights are not)"), game.m_isClustered ? 1u : 0u,
                scene.m_isClustered ? 1u : 0u);
            showRow(SelectDebugText(language, "箱の数（横）", "Clusters (X)"), game.m_clusterCountX, scene.m_clusterCountX);
            showRow(SelectDebugText(language, "箱の数（縦）", "Clusters (Y)"), game.m_clusterCountY, scene.m_clusterCountY);
            showRow(SelectDebugText(language, "箱の数（奥）", "Clusters (Z)"), game.m_clusterCountZ, scene.m_clusterCountZ);
            showRow(SelectDebugText(language, "光の番号の列の長さ", "Cluster list entries"), game.m_clusterIndexCount, scene.m_clusterIndexCount);
            showRow(SelectDebugText(language, "一番多い箱の光の数", "Most lights in one cluster"), game.m_maxCountPerCluster, scene.m_maxCountPerCluster);
            showRow(SelectDebugText(language, "列に入らなかった光", "Lights dropped from the lists"), game.m_droppedLightCount, scene.m_droppedLightCount);
            // 箱の奥に分ける深さの範囲（見えている光がある範囲に合わせた値。箱を使っていない視点は 0）
            const auto showDepthRow = [](const char* label, float gameValue, float sceneValue) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(label);
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", static_cast<double>(gameValue));
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", static_cast<double>(sceneValue));
            };
            showDepthRow(SelectDebugText(language, "箱の奥の範囲の手前（m）", "Cluster depth range near (m)"), game.m_clusterNearDepth, scene.m_clusterNearDepth);
            showDepthRow(SelectDebugText(language, "箱の奥の範囲の奥（m）", "Cluster depth range far (m)"), game.m_clusterFarDepth, scene.m_clusterFarDepth);
            ImGui::EndTable();
        }
        // 自動の露出（9e5c）: 視点ごとの今の倍率と平均の明るさ（数フレーム遅れて読んだ値。カメラの自動の露出が off の視点は、最後に合わせた値のまま）
        ImGui::SeparatorText(SelectDebugText(language, "自動の露出###Auto exposure", "Auto exposure"));
        if (ImGui::BeginTable("##AutoExposure", 3, kTableFlags)) {
            ImGui::TableSetupColumn(SelectDebugText(language, "値###Value", "Value"));
            ImGui::TableSetupColumn("Game");
            ImGui::TableSetupColumn("Scene");
            ImGui::TableHeadersRow();
            const auto readValue = [&renderSystem](const char* name, std::uint32_t element) {
                const std::span<const std::byte> bytes = renderSystem.GetDebugReadbackBytes(name);
                float value = 0.0f;
                if (bytes.size() >= (element + 1u) * sizeof(float)) {
                    std::memcpy(&value, bytes.data() + element * sizeof(float), sizeof(float));
                }
                return value;
            };
            const auto showValueRow = [&readValue](const char* label, std::uint32_t element, const char* format) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(label);
                ImGui::TableNextColumn();
                ImGui::Text(format, static_cast<double>(readValue("AutoExposure.Main", element)));
                ImGui::TableNextColumn();
                ImGui::Text(format, static_cast<double>(readValue("AutoExposure.Editor", element)));
            };
            showValueRow(SelectDebugText(language, "倍率", "Scale"), kAutoExposureScaleElement, "%.3f");
            showValueRow(SelectDebugText(language, "平均の明るさ", "Average luminance"), kAutoExposureAverageLuminanceElement, "%.4f");
            ImGui::EndTable();
        }
        ImGui::End();
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
