#include "Engine/DebugTools/AboutWindow.h"

#if ENGINE_DEBUG_TOOLS

#include <string>
#include <string_view>
#include <utility>

#include "Engine/DebugTools/BuildInfo.h"
#include "Engine/Graphics/Animation/ModelPhysicsRuntime.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        /// @brief 窓の ID（言語で変えない。FW12-DBG-002）。
        constexpr const char* kPopupId = "###AboutFramework";

        /// @brief 名前と値の 1 行。
        void ShowRow(const char* name, std::string_view value) { ImGui::Text("%s: %.*s", name, static_cast<int>(value.size()), value.data()); }
    } // namespace

    void AboutWindow::Show(DebugLanguage language) {
        const std::string title = std::string(SelectDebugText(language, "この版について", "About")) + kPopupId;
        if (m_isOpenRequested) {
            ImGui::OpenPopup(title.c_str());
            m_isOpenRequested = false;
        }
        if (!ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        ImGui::TextUnformatted("DirectX12_Framework (FW12)");
        ImGui::Separator();
        ShowRow(SelectDebugText(language, "コミット", "Commit"), GetBuildCommit());
        ShowRow(SelectDebugText(language, "構成", "Configuration"), GetBuildConfiguration());
        ShowRow("GPU", m_adapterName.empty() ? std::string_view("?") : std::string_view(m_adapterName));
        ShowRow("Dear ImGui", IMGUI_VERSION);
        ShowRow("Jolt Physics", GetJoltPhysicsVersionText());
        ImGui::Separator();
        if (ImGui::Button(SelectDebugText(language, "閉じる###Close", "Close")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
