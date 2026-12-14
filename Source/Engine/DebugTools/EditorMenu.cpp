#include "Engine/DebugTools/EditorMenu.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <string_view>
#include <utility>

#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        /// @brief 表示の名前（日本語は "<日本語>###<英語>"、英語は "<英語>"。FW12-DBG-002）。
        [[nodiscard]] std::string MakeLabel(const std::string& label, const std::string& labelEnglish, DebugLanguage language) {
            if (language == DebugLanguage::Japanese && !label.empty()) {
                return label + "###" + labelEnglish;
            }
            return labelEnglish;
        }

        /// @brief 並びの鍵（一番上のメニュー、メニューの中の並び）。
        [[nodiscard]] bool IsOrderedBefore(const EditorMenuItem& a, const EditorMenuItem& b) {
            if (a.m_menu != b.m_menu) {
                return a.m_menu < b.m_menu;
            }
            return a.m_order < b.m_order;
        }
    } // namespace

    const char* GetEditorMenuLabel(EditorMenuKind menu, DebugLanguage language) {
        switch (menu) {
        case EditorMenuKind::File: return SelectDebugText(language, "ファイル###File", "File");
        case EditorMenuKind::Edit: return SelectDebugText(language, "編集###Edit", "Edit");
        case EditorMenuKind::Assets: return SelectDebugText(language, "資産###Assets", "Assets");
        case EditorMenuKind::GameObject: return "GameObject"; // 型の名前なので訳さない
        case EditorMenuKind::Component: return "Component";
        case EditorMenuKind::Window: return SelectDebugText(language, "窓###Window", "Window");
        case EditorMenuKind::Help: return SelectDebugText(language, "ヘルプ###Help", "Help");
        }
        return "?";
    }

    void EditorMenu::AddItem(EditorMenuItem item) {
        // 同じ鍵の項目の後ろに入れる（同じ値は足した順）
        const auto position = std::upper_bound(m_items.begin(), m_items.end(), item, IsOrderedBefore);
        m_items.insert(position, std::move(item));
    }

    bool EditorMenu::HasItems(EditorMenuKind menu) const {
        return std::any_of(m_items.begin(), m_items.end(), [menu](const EditorMenuItem& item) { return item.m_menu == menu; });
    }

    void EditorMenu::Show(DebugLanguage language) {
        if (!ImGui::BeginMainMenuBar()) {
            return;
        }
        for (std::size_t i = 0; i < kEditorMenuKindCount; ++i) {
            const auto menu = static_cast<EditorMenuKind>(i);
            if (!HasItems(menu)) {
                continue;
            }
            if (ImGui::BeginMenu(GetEditorMenuLabel(menu, language))) {
                ShowMenu(menu, language);
                ImGui::EndMenu();
            }
        }
        // 右の端に、今の場面の名前（エンジン化の E2 ⑤）
        if (m_statusTextSource) {
            const std::string status = m_statusTextSource(language);
            const std::string buttonLabel = m_statusButtonLabel ? m_statusButtonLabel(language) : std::string();
            if (!status.empty()) {
                const ImGuiStyle& style = ImGui::GetStyle();
                const float buttonWidth = buttonLabel.empty() ? 0.0f : ImGui::CalcTextSize(buttonLabel.c_str(), nullptr, true).x + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
                const float width = ImGui::CalcTextSize(status.c_str()).x + style.ItemSpacing.x * 2.0f + buttonWidth;
                ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - width));
                if (!buttonLabel.empty() && ImGui::SmallButton(buttonLabel.c_str()) && m_onStatusButton) {
                    m_onStatusButton();
                }
                if (!buttonLabel.empty()) {
                    ImGui::SameLine();
                }
                ImGui::TextUnformatted(status.c_str());
            }
        }
        ImGui::EndMainMenuBar();
    }

    void EditorMenu::ShowMenu(EditorMenuKind menu, DebugLanguage language) {
        // 下のメニューは、その名前の最初の項目の場所に 1 回だけ出し、中に同じ名前の項目を全部並べる
        std::vector<std::string_view> shownSubMenus;
        bool isFirst = true;
        for (const EditorMenuItem& item : m_items) {
            if (item.m_menu != menu) {
                continue;
            }
            if (!item.m_subMenuEnglish.empty() &&
                std::find(shownSubMenus.begin(), shownSubMenus.end(), std::string_view(item.m_subMenuEnglish)) != shownSubMenus.end()) {
                continue;
            }
            if (item.m_hasSeparatorBefore && !isFirst) {
                ImGui::Separator();
            }
            isFirst = false;
            if (item.m_subMenuEnglish.empty()) {
                ShowItem(item, language);
                continue;
            }
            shownSubMenus.push_back(item.m_subMenuEnglish);
            if (!ImGui::BeginMenu(MakeLabel(item.m_subMenu, item.m_subMenuEnglish, language).c_str())) {
                continue;
            }
            bool isFirstInSubMenu = true;
            for (const EditorMenuItem& subItem : m_items) {
                if (subItem.m_menu != menu || subItem.m_subMenuEnglish != item.m_subMenuEnglish) {
                    continue;
                }
                if (subItem.m_hasSeparatorBefore && !isFirstInSubMenu) {
                    ImGui::Separator();
                }
                isFirstInSubMenu = false;
                ShowItem(subItem, language);
            }
            ImGui::EndMenu();
        }
    }

    void EditorMenu::ShowItem(const EditorMenuItem& item, DebugLanguage language) {
        if (item.m_showContents) {
            item.m_showContents(language);
            return;
        }
        const std::string label = MakeLabel(item.m_label, item.m_labelEnglish, language);
        const bool isChecked = item.m_isChecked && item.m_isChecked();
        const bool isEnabled = !item.m_isEnabled || item.m_isEnabled();
        if (ImGui::MenuItem(label.c_str(), item.m_shortcut.empty() ? nullptr : item.m_shortcut.c_str(), isChecked, isEnabled) && item.m_onSelected) {
            item.m_onSelected();
        }
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
