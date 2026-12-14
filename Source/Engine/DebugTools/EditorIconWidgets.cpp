#include "Engine/DebugTools/EditorIconWidgets.h"

#if ENGINE_DEBUG_TOOLS

#include <format>
#include <string>

#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        /// @brief 選んでいない印の明るさ（白の印に掛ける灰）。
        constexpr float kIdleTone = 0.78f;

        /// @brief テクスチャの番号（SRV の枡の GPU のハンドルの値）を ImGui の絵の参照にする。
        [[nodiscard]] ImTextureRef MakeIconTextureRef(std::uint64_t textureId) { return ImTextureRef(static_cast<ImTextureID>(textureId)); }
    } // namespace

    bool EditorIconButton(const EditorIcons& icons, const char* id, EditorIcon icon, const char* fallbackLabel, const char* tooltip, const EditorIconButtonOptions& options) {
        if (options.m_isSelected) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        }
        ImGui::BeginDisabled(!options.m_isEnabled);
        bool isClicked = false;
        if (icons.Has(icon)) {
            const float tone = options.m_isSelected ? 1.0f : kIdleTone;
            const float size = GetEditorIconSize();
            isClicked = ImGui::ImageButton(id, MakeIconTextureRef(icons.GetTextureId(icon, size)), ImVec2(size, size), ImVec2(0.0f, 0.0f),
                ImVec2(1.0f, 1.0f), ImVec4(0.0f, 0.0f, 0.0f, 0.0f), ImVec4(tone, tone, tone, 1.0f));
        }
        else {
            // 印が無いときは文字のボタン（ID は印のときと同じ英語。見える文字だけ言語で変わる。FW12-DBG-002）
            const std::string label = std::format("{}###{}", fallbackLabel, id);
            isClicked = ImGui::Button(label.c_str(), ImVec2(0.0f, GetEditorIconButtonHeight()));
        }
        ImGui::EndDisabled();
        if (options.m_isSelected) {
            ImGui::PopStyleColor();
        }
        if (tooltip != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", tooltip);
        }
        return isClicked;
    }

    bool EditorIconImage(const EditorIcons& icons, EditorIcon icon, float red, float green, float blue, float alpha) {
        if (!icons.Has(icon)) {
            return false;
        }
        const float size = GetEditorIconSize();
        ImGui::ImageWithBg(MakeIconTextureRef(icons.GetTextureId(icon, size)), ImVec2(size, size), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
            ImVec4(0.0f, 0.0f, 0.0f, 0.0f), ImVec4(red, green, blue, alpha));
        return true;
    }

    float GetEditorIconSize() { return EditorIcons::kIconSize * ImGui::GetStyle().FontScaleDpi; }

    float GetEditorIconButtonWidth() { return GetEditorIconSize() + ImGui::GetStyle().FramePadding.x * 2.0f; }

    float GetEditorIconButtonHeight() { return GetEditorIconSize() + ImGui::GetStyle().FramePadding.y * 2.0f; }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
