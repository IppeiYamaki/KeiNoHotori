#include "Engine/DebugTools/RenderGraphDebugPanel.h"

#if ENGINE_DEBUG_TOOLS
#include <algorithm>
#include <cstddef>
#include <cstdio>

#include "ThirdParty/imgui/imgui.h"

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/Render/RenderGraph.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    namespace {
        /// @brief 窓の ID（### の後ろ。FW12-DBG-002）。既定の配置の登録にも使う。
        constexpr const char* kWindowId = "Render graph";

        constexpr ImVec4 kErrorColor(0.95f, 0.35f, 0.30f, 1.0f);
        constexpr ImU32 kLifetimeColor = IM_COL32(70, 120, 200, 110);  ///< 寿命の帯
        constexpr ImU32 kExtendedColor = IM_COL32(200, 150, 60, 110);  ///< 途中の的の表示で延ばした分の帯

        /// @brief 使い方の 1 文字（R: 読む、W: 描く、A: 加算で描く）。
        [[nodiscard]] const char* GetAccessLetter(int access) {
            switch (static_cast<RenderGraphAccess>(access)) {
            case RenderGraphAccess::Read:
                return "R";
            case RenderGraphAccess::Write:
                return "W";
            case RenderGraphAccess::Accumulate:
                return "A";
            }
            return "";
        }
    } // namespace

    RenderGraphDebugPanel::RenderGraphDebugPanel(DebugImGuiSystem& imGuiSystem, RenderSystem& renderSystem) : m_imGuiSystem(&imGuiSystem), m_renderSystem(&renderSystem) {
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::Bottom);
    }

    void RenderGraphDebugPanel::Show() {
        if (!m_isEnabled) {
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        bool isOpen = true;
        if (ImGui::Begin(SelectDebugText(language, "Render Graph###Render graph", "Render graph###Render graph"), &isOpen)) {
            bool isRenderGraphEnabled = m_renderSystem->IsRenderGraphEnabled();
            if (ImGui::Checkbox(SelectDebugText(language, "後処理を Render Graph の道で描く", "Draw the post effects with the render graph"), &isRenderGraphEnabled)) {
                m_renderSystem->SetRenderGraphEnabled(isRenderGraphEnabled);
            }
            ImGui::TextDisabled("%s", SelectDebugText(language, "この回だけ切り替わる（起動の値は settings.json の graphics.renderGraph）",
                "Applies to this run only (the start value is graphics.renderGraph in settings.json)"));

            const RenderGraphSnapshot& snapshot = m_renderSystem->GetRenderGraphSnapshot();
            if (!snapshot.m_isWritten) {
                ImGui::TextUnformatted(SelectDebugText(language, "まだグラフを組んでいない（道を切り替えると、次のフレームから出る）",
                    "No render graph has been built yet (it appears from the next frame after switching)"));
            }
            else {
                if (snapshot.m_error != RenderGraphError::None) {
                    ImGui::TextColored(kErrorColor, "%s: %s", SelectDebugText(language, "誤り（今の道で描いた）", "Error (drawn without the graph)"), snapshot.m_errorText.c_str());
                }
                else if (!snapshot.m_isEnabled) {
                    ImGui::TextUnformatted(SelectDebugText(language, "今は今の道で描いている（下は前に組んだときの様子）", "Drawn without the graph now (the last built graph is shown)"));
                }
                ImGui::Text("%s: %zu  %s: %zu  %s: %u  %s: %u", SelectDebugText(language, "パス", "Passes"), snapshot.m_passes.size(), SelectDebugText(language, "資源", "Resources"),
                    snapshot.m_resources.size(), SelectDebugText(language, "依存", "Dependencies"), snapshot.m_dependencyCount, SelectDebugText(language, "バリア", "Barriers"),
                    snapshot.m_barrierCount);

                // 資源ごとの寿命の帯（列はパスの番号。R・W・A は使い方。帯は最初に使うパスから最後に使うパスまで）
                const int passCount = static_cast<int>(snapshot.m_passes.size());
                constexpr int kMaxColumns = 63;
                const int columnCount = std::min(passCount, kMaxColumns) + 1;
                constexpr ImGuiTableFlags kTableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX;
                if (passCount > 0 && ImGui::BeginTable("##Lifetimes", columnCount, kTableFlags)) {
                    ImGui::TableSetupColumn(SelectDebugText(language, "資源", "Resource"));
                    for (int pass = 0; pass + 1 < columnCount; ++pass) {
                        char label[8];
                        std::snprintf(label, sizeof(label), "%d", pass);
                        ImGui::TableSetupColumn(label);
                    }
                    ImGui::TableHeadersRow();
                    for (std::size_t resource = 0; resource < snapshot.m_resources.size(); ++resource) {
                        const RenderGraphSnapshot::Resource& row = snapshot.m_resources[resource];
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::Text("%s%s", row.m_name.c_str(), row.m_kind == RenderGraphResourceKind::External ? SelectDebugText(language, "（外）", " (ext)") : "");
                        if (row.m_lifetime.m_isExtended && ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("%s", SelectDebugText(language, "途中の的の表示で見ているので、最後のパスまで生かす", "Viewed as a debug target, so it lives to the last pass"));
                        }
                        for (int pass = 0; pass + 1 < columnCount; ++pass) {
                            ImGui::TableNextColumn();
                            const bool isInLifetime = row.m_lifetime.m_firstPass >= 0 && pass >= row.m_lifetime.m_firstPass && pass <= row.m_lifetime.m_lastPass;
                            if (isInLifetime) {
                                const int access = resource < snapshot.m_passes[static_cast<std::size_t>(pass)].m_accesses.size() ? snapshot.m_passes[static_cast<std::size_t>(pass)].m_accesses[resource] : -1;
                                const bool isExtendedPart = row.m_lifetime.m_isExtended && access < 0 && pass > row.m_lifetime.m_firstPass;
                                ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, isExtendedPart ? kExtendedColor : kLifetimeColor);
                                if (access >= 0) {
                                    ImGui::TextUnformatted(GetAccessLetter(access));
                                }
                            }
                        }
                    }
                    ImGui::EndTable();
                }
                // パスの番号と名前
                if (ImGui::TreeNodeEx(SelectDebugText(language, "パスの列", "Passes"), ImGuiTreeNodeFlags_DefaultOpen)) {
                    for (int pass = 0; pass < passCount; ++pass) {
                        ImGui::Text("%d: %s", pass, snapshot.m_passes[static_cast<std::size_t>(pass)].m_name.c_str());
                    }
                    ImGui::TreePop();
                }
                ImGui::TextDisabled("%s", SelectDebugText(language, "R: 読む  W: 描く  A: 加算で描く（前の中身を読む）",
                    "R: read  W: write  A: accumulate (reads the previous contents)"));
            }
        }
        ImGui::End();
        if (!isOpen) {
            m_isEnabled = false;
        }
    }
} // namespace Engine
#endif
