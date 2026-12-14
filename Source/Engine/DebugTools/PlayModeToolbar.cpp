#include "Engine/DebugTools/PlayModeToolbar.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <string>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/DebugTools/EditorIconWidgets.h"
#include "Engine/DebugTools/EditorIcons.h"
#include "Engine/DebugTools/PlayModeState.h"
#include "Engine/Platform/Time.h"
#include "Engine/Utility/DebugLanguage.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        /// @brief 配置の一覧に出す名前（9l）。
        [[nodiscard]] const char* GetLayoutLabel(DebugLayout layout, DebugLanguage language) {
            switch (layout) {
            case DebugLayout::FourColumns: return SelectDebugText(language, "4 列（既定）", "Four Columns (default)");
            case DebugLayout::Classic: return SelectDebugText(language, "従来", "Classic");
            case DebugLayout::Tall: return SelectDebugText(language, "縦長", "Tall");
            case DebugLayout::Wide: return SelectDebugText(language, "横長", "Wide");
            }
            return "?";
        }

        /// @brief 一覧に並べる配置（DebugLayout の順）。
        constexpr std::array<DebugLayout, kDebugLayoutCount> kLayouts{ DebugLayout::FourColumns, DebugLayout::Classic, DebugLayout::Tall, DebugLayout::Wide };

        /// @brief 一覧の項目の名前（ID は ### の後ろの英語の名前。言語で変えない。FW12-DBG-002）。
        [[nodiscard]] std::string MakeLayoutItemLabel(DebugLayout layout, DebugLanguage language) {
            return std::format("{}###{}", GetLayoutLabel(layout, language), GetDebugLayoutKey(layout));
        }

        /// @brief 「<今の配置> に戻す」の名前（文に今の配置の名前が入るので、英語の側にも ### を付けて ID を RebuildLayout に固定する（FW12-DBG-002 の
        ///        「英語の側は英語だけ」から外す訳））。
        [[nodiscard]] std::string MakeRebuildLayoutLabel(DebugLayout current, DebugLanguage language) {
            return std::format("{}###RebuildLayout", language == DebugLanguage::Japanese ? std::format("「{}」に戻す", GetLayoutLabel(current, language))
                                                                                          : std::format("Reset \"{}\"", GetLayoutLabel(current, language)));
        }

        /// @brief 帯の印の種類。
        enum class ToolbarIcon : std::uint8_t {
            Play,  ///< ▷（再生）
            Stop,  ///< □（停止）
            Pause, ///< ‖（一時停止）
            Step,  ///< ▷|（1 フレーム進める）
        };

        /// @brief 図形の印のボタンの幅（行の高さの倍。横長にして押しやすくする。アイコンの絵が無いときに使う）。
        constexpr float kButtonWidthRatio = 1.6f;

        /// @brief 図形の印の大きさ（行の高さに対する割合）。
        constexpr float kIconSizeRatio = 0.5f;

        /// @brief 再生と停止のアイコンのボタンの、枠の左右の余白（画素。横に広げて押しやすくする。8c-2c）。
        constexpr float kIconButtonPaddingX = 10.0f;

        /// @brief 印を、center を中心にした 1 辺 size の正方形の中へ描く。
        void DrawIcon(ImDrawList& drawList, ToolbarIcon icon, const ImVec2& center, float size, ImU32 color) {
            const float half = size * 0.5f;
            switch (icon) {
            case ToolbarIcon::Play:
                drawList.AddTriangleFilled(ImVec2(center.x - half * 0.8f, center.y - half), ImVec2(center.x - half * 0.8f, center.y + half), ImVec2(center.x + half, center.y), color);
                break;
            case ToolbarIcon::Stop:
                drawList.AddRectFilled(ImVec2(center.x - half * 0.85f, center.y - half * 0.85f), ImVec2(center.x + half * 0.85f, center.y + half * 0.85f), color);
                break;
            case ToolbarIcon::Pause:
                drawList.AddRectFilled(ImVec2(center.x - half * 0.85f, center.y - half), ImVec2(center.x - half * 0.25f, center.y + half), color);
                drawList.AddRectFilled(ImVec2(center.x + half * 0.25f, center.y - half), ImVec2(center.x + half * 0.85f, center.y + half), color);
                break;
            case ToolbarIcon::Step:
                drawList.AddTriangleFilled(ImVec2(center.x - half, center.y - half), ImVec2(center.x - half, center.y + half), ImVec2(center.x + half * 0.45f, center.y), color);
                drawList.AddRectFilled(ImVec2(center.x + half * 0.55f, center.y - half), ImVec2(center.x + half, center.y + half), color);
                break;
            }
        }

        /// @brief 印のボタン。押されたフレームに true。
        /// @param id        ID（"##" で始まる英語。見える文字は無いので、言語で変えない。FW12-DBG-002）
        /// @param isEnabled 押せるか（押せなければ暗い色）
        /// @param isCurrent 今の状態の印か（押したときの地の色で出す）
        /// @param tooltip   説明（言語ごとの文。押せないときも出す）
        bool IconButton(const char* id, ToolbarIcon icon, bool isEnabled, bool isCurrent, const char* tooltip) {
            const float height = ImGui::GetFrameHeight();
            if (isCurrent) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            }
            ImGui::BeginDisabled(!isEnabled);
            const bool isClicked = ImGui::Button(id, ImVec2(height * kButtonWidthRatio, height));
            // 印の色は文字の色（押せないときは、BeginDisabled の薄さが掛かる）
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            DrawIcon(*ImGui::GetWindowDrawList(), icon, ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f), height * kIconSizeRatio, ImGui::GetColorU32(ImGuiCol_Text));
            ImGui::EndDisabled();
            if (isCurrent) {
                ImGui::PopStyleColor();
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", tooltip);
            }
            return isClicked;
        }

        /// @brief 帯の印のボタン。アイコンの絵が読めていれば絵で（8c-2c）、無ければ図形で描く。押されたフレームに true。
        bool ToolbarButton(const EditorIcons& icons, const char* id, ToolbarIcon shape, EditorIcon icon, bool isEnabled, bool isCurrent, const char* tooltip) {
            if (icons.Has(icon)) {
                return EditorIconButton(icons, id, icon, "", tooltip, EditorIconButtonOptions{ isCurrent, isEnabled });
            }
            return IconButton(id, shape, isEnabled, isCurrent, tooltip);
        }

        /// @brief 帯の印のボタンの幅（絵は印の幅と枠の余白、図形は行の高さの倍）。
        [[nodiscard]] float GetToolbarButtonWidth(const EditorIcons& icons, EditorIcon icon) {
            return icons.Has(icon) ? GetEditorIconButtonWidth() : ImGui::GetFrameHeight() * kButtonWidthRatio;
        }
    } // namespace

    PlayModeToolbar::PlayModeToolbar(DebugImGuiSystem& imGuiSystem, const EditorIcons& icons, float fixedDeltaTime)
        : m_imGuiSystem(&imGuiSystem)
        , m_icons(&icons)
        , m_fixedDeltaTime(fixedDeltaTime) {}

    void PlayModeToolbar::Show(PlayModeState& state, bool isBarVisible, bool isInputBlocked) {
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        // ショートカット（入力欄を使っている間は効かない。どの窓が前でも効く。キーは ImGui の io から読む）
        const ImGuiIO& io = ImGui::GetIO();
        bool isStepRequested = false;
        if (!isInputBlocked && !io.WantTextInput && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P, false)) {
            if (io.KeyAlt) {
                isStepRequested = true;
            }
            else if (io.KeyShift) {
                state.RequestTogglePause();
            }
            else {
                state.RequestTogglePlay();
            }
        }
        // 帯の中身（DebugImGuiSystem::NewFrame が場所を取った窓に足す）。再生と停止の印は真ん中に、窓の配置の一覧は右の端に並べる（9l）。
        // 帯を出さないフレーム（Game の窓の最大表示で帯も隠す。NewFrame も場所を取っていない）は、窓を始めない（ショートカットだけを受ける）
        if (isBarVisible && DebugImGuiSystem::BeginMainToolbar()) {
            const PlayState current = state.GetState();
            // 再生と停止の印は横に広げて押しやすくする（アイコンの絵は、枠の左右の余白を広げる。図形の印は、行の高さの倍の幅）
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kIconButtonPaddingX, ImGui::GetStyle().FramePadding.y));
            ImGui::BeginDisabled(isInputBlocked);
            constexpr std::array<EditorIcon, 4> kPlayIcons = { EditorIcon::Play, EditorIcon::Stop, EditorIcon::Pause, EditorIcon::Step };
            float totalWidth = ImGui::GetStyle().ItemSpacing.x * static_cast<float>(kPlayIcons.size() - 1);
            for (const EditorIcon icon : kPlayIcons) {
                totalWidth += GetToolbarButtonWidth(*m_icons, icon);
            }
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), (ImGui::GetWindowWidth() - totalWidth) * 0.5f));
            // ▷ はいつも押せる（再生の間は何もしない。一時停止の間は続きから再生する。これは Ctrl + Shift + P と同じで、一時停止の間の Ctrl + P は □ と同じ）。
            // 停止の間は ‖ と ▷| を押せない
            const char* const playTooltip = current == PlayState::Paused ? SelectDebugText(language, "続きから再生（Ctrl + Shift + P）", "Resume (Ctrl+Shift+P)")
                                                                         : SelectDebugText(language, "再生（Ctrl + P）", "Play (Ctrl+P)");
            if (ToolbarButton(*m_icons, "##Play", ToolbarIcon::Play, EditorIcon::Play, true, current == PlayState::Playing, playTooltip)) {
                state.RequestPlay();
            }
            ImGui::SameLine();
            if (ToolbarButton(*m_icons, "##Stop", ToolbarIcon::Stop, EditorIcon::Stop, current != PlayState::Stopped, false,
                    SelectDebugText(language, "停止。場面をコードの初めの形に戻す（Ctrl + P）", "Stop and reset the scene (Ctrl+P)"))) {
                state.RequestStop();
            }
            ImGui::SameLine();
            if (ToolbarButton(*m_icons, "##Pause", ToolbarIcon::Pause, EditorIcon::Pause, current != PlayState::Stopped, current == PlayState::Paused,
                    SelectDebugText(language, "一時停止（Ctrl + Shift + P）", "Pause (Ctrl+Shift+P)"))) {
                state.RequestTogglePause();
            }
            ImGui::SameLine();
            if (ToolbarButton(*m_icons, "##Step", ToolbarIcon::Step, EditorIcon::Step, current == PlayState::Paused, false,
                    SelectDebugText(language, "1 フレーム進める（Ctrl + Alt + P）", "Step one frame (Ctrl+Alt+P)"))) {
                isStepRequested = true;
            }
            ImGui::EndDisabled();
            ImGui::PopStyleVar();
            // 右の端: 窓の配置の一覧（Unity の右上の Layout。9l。8c-2c からの「既定の配置に戻す」の印を替えた）。選ぶと、次のフレームの NewFrame で当たる。
            // 狭い窓では、真ん中の印の後ろに続ける
            ImGui::SameLine();
            ShowLayoutMenu(language);
        }
        if (isBarVisible) {
            ImGui::End();
        }
        // 1 フレーム進めるは、一時停止の間だけ（再生の間に Time::RequestStep を頼むと、次のフレームの経過時間が変わるため）
        if (isStepRequested && state.IsPaused()) {
            state.RequestStep();
            Time::RequestStep(m_fixedDeltaTime);
        }
    }
    void PlayModeToolbar::ShowLayoutMenu(DebugLanguage language) {
        const ImGuiStyle& style = ImGui::GetStyle();
        const DebugLayout current = m_imGuiSystem->GetLayout();
        // 一覧の幅は、いちばん長い名前と ▼ の分。印（読めたときだけ。押せない絵）を前に置き、合わせて右の端に寄せる
        float labelWidth = 0.0f;
        for (const DebugLayout layout : kLayouts) {
            labelWidth = std::max(labelWidth, ImGui::CalcTextSize(GetLayoutLabel(layout, language)).x);
        }
        const float comboWidth = labelWidth + ImGui::GetFrameHeight() + style.FramePadding.x * 2.0f;
        const bool hasIcon = m_icons->Has(EditorIcon::ResetLayout);
        const float totalWidth = (hasIcon ? GetEditorIconSize() + style.ItemSpacing.x : 0.0f) + comboWidth;
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - style.WindowPadding.x - totalWidth));
        if (hasIcon) {
            // 印は部品の行の高さの真ん中に置く（押せない絵なので、枠の上下の余白の分だけ下げる）
            const float cursorY = ImGui::GetCursorPosY();
            ImGui::SetCursorPosY(cursorY + std::max(0.0f, (ImGui::GetFrameHeight() - GetEditorIconSize()) * 0.5f));
            static_cast<void>(EditorIconImage(*m_icons, EditorIcon::ResetLayout, 1.0f, 1.0f, 1.0f, 1.0f));
            ImGui::SameLine();
            ImGui::SetCursorPosY(cursorY);
        }
        ImGui::SetNextItemWidth(comboWidth);
        if (ImGui::BeginCombo("##Layout", GetLayoutLabel(current, language))) {
            for (const DebugLayout layout : kLayouts) {
                // 選ぶと、その配置を作り直す（選んでいる配置を選んでも、手で動かした窓が戻る）
                if (ImGui::Selectable(MakeLayoutItemLabel(layout, language).c_str(), layout == current)) {
                    m_imGuiSystem->RequestLayout(layout);
                }
            }
            ImGui::Separator();
            if (ImGui::Selectable(MakeRebuildLayoutLabel(current, language).c_str(), false)) {
                m_imGuiSystem->RequestLayoutRebuild();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", SelectDebugText(language, "手で動かした窓を、選んでいる配置に戻す（次のフレームで当たる）",
                                            "Put the windows back into the selected layout (applied next frame)"));
            }
            ImGui::EndCombo();
        }
        else if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", SelectDebugText(language, "窓の配置を選ぶ（次のフレームで当たる）", "Choose the window layout (applied next frame)"));
        }
    }

    void PlayModeToolbar::ShowLayoutMenuItems(DebugLanguage language) {
        const DebugLayout current = m_imGuiSystem->GetLayout();
        for (const DebugLayout layout : kLayouts) {
            if (ImGui::MenuItem(MakeLayoutItemLabel(layout, language).c_str(), nullptr, layout == current)) {
                m_imGuiSystem->RequestLayout(layout);
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem(MakeRebuildLayoutLabel(current, language).c_str())) {
            m_imGuiSystem->RequestLayoutRebuild();
        }
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
