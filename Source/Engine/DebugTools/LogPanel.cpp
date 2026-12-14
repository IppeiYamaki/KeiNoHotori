#include "Engine/DebugTools/LogPanel.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <format>
#include <string>
#include <string_view>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/DebugTools/EditorIconWidgets.h"
#include "Engine/DebugTools/EditorIcons.h"
#include "Engine/Utility/DebugLanguage.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        constexpr ImVec4 kWarnColor(1.0f, 0.85f, 0.35f, 1.0f);  ///< Warn の行の色（黄）
        constexpr ImVec4 kErrorColor(1.0f, 0.45f, 0.40f, 1.0f); ///< Error の行の色（赤）
        constexpr double kCopiedMessageSeconds = 2.0;           ///< 「コピーした」を出す秒数（SceneDebugPanel の「コピーした」と同じ）
        constexpr float kLevelCountSpacing = 4.0f;              ///< 上の帯の、重大度の印と数の間（ピクセル。8c-2c）

        /// @brief 重大度の並びの番号（m_isLevelShown の番号）。
        [[nodiscard]] std::size_t ToIndex(LogLevel level) { return static_cast<std::size_t>(level); }

        /// @brief コピーする行の頭（Logger が出力の窓に出す行と同じ接頭辞）。
        [[nodiscard]] std::string_view ToLevelPrefix(LogLevel level) {
            switch (level) {
            case LogLevel::Info:
                return "[Info] ";
            case LogLevel::Warn:
                return "[Warn] ";
            case LogLevel::Error:
                return "[Error] ";
            }
            return "[?] ";
        }

        /// @brief ImGui の複数選択の頼み（全部を選ぶ・外す、範囲を選ぶ・外す）を、選んだ行の連番の集合に当てる。範囲は、出す行の中の番号で、両端を含む。
        void ApplySelectionRequests(const ImGuiMultiSelectIO& io, const std::vector<LogEntry>& entries, const std::vector<std::size_t>& shownIndices,
            std::set<std::uint64_t>& selectedSequences) {
            const ImGuiSelectionUserData shownCount = static_cast<ImGuiSelectionUserData>(shownIndices.size());
            for (const ImGuiSelectionRequest& request : io.Requests) {
                if (request.Type == ImGuiSelectionRequestType_SetAll) {
                    selectedSequences.clear();
                    if (request.Selected) {
                        for (const std::size_t index : shownIndices) {
                            selectedSequences.insert(entries[index].m_sequence);
                        }
                    }
                }
                else if (request.Type == ImGuiSelectionRequestType_SetRange) {
                    const ImGuiSelectionUserData first = std::max<ImGuiSelectionUserData>(std::min(request.RangeFirstItem, request.RangeLastItem), 0);
                    const ImGuiSelectionUserData last = std::min<ImGuiSelectionUserData>(std::max(request.RangeFirstItem, request.RangeLastItem), shownCount - 1);
                    for (ImGuiSelectionUserData row = first; row <= last; ++row) {
                        const std::uint64_t sequence = entries[shownIndices[static_cast<std::size_t>(row)]].m_sequence;
                        if (request.Selected) {
                            selectedSequences.insert(sequence);
                        }
                        else {
                            selectedSequences.erase(sequence);
                        }
                    }
                }
            }
        }
    } // namespace

    LogPanel::LogPanel(DebugImGuiSystem& imGuiSystem, const EditorIcons& icons) : m_imGuiSystem(&imGuiSystem), m_icons(&icons) {
        // 既定の配置では真ん中の下（資産の窓とタブで並ぶ）
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::Bottom);
    }

    bool LogPanel::CopyNewEntries() {
        const std::size_t firstNew = m_entries.size();
        m_lastSequence = Logger::CopyHistorySince(m_lastSequence, m_entries);
        for (std::size_t i = firstNew; i < m_entries.size(); ++i) {
            m_infoCount += m_entries[i].m_level == LogLevel::Info ? 1 : 0;
            m_warnCount += m_entries[i].m_level == LogLevel::Warn ? 1 : 0;
            m_errorCount += m_entries[i].m_level == LogLevel::Error ? 1 : 0;
        }
        const bool hasNewEntries = m_entries.size() > firstNew;
        if (m_entries.size() > Logger::kHistoryCapacity) {
            m_entries.erase(m_entries.begin(), m_entries.begin() + static_cast<std::ptrdiff_t>(m_entries.size() - Logger::kHistoryCapacity));
            // 捨てた行の選択を外す（連番は古い順に増えるので、残った一番古い行より前の連番を外す）
            m_selectedSequences.erase(m_selectedSequences.begin(), m_selectedSequences.lower_bound(m_entries.front().m_sequence));
        }
        return hasNewEntries;
    }

    void LogPanel::CollectShownEntries() {
        m_shownIndices.clear();
        for (std::size_t i = 0; i < m_entries.size(); ++i) {
            if (m_isLevelShown[ToIndex(m_entries[i].m_level)]) {
                m_shownIndices.push_back(i);
            }
        }
    }

    bool LogPanel::HasShownSelection() const {
        return std::any_of(m_shownIndices.begin(), m_shownIndices.end(), [this](std::size_t index) { return m_selectedSequences.contains(m_entries[index].m_sequence); });
    }

    void LogPanel::CopyToClipboard(bool isSelectedOnly) {
        std::string text;
        std::size_t lineCount = 0;
        for (const std::size_t index : m_shownIndices) {
            const LogEntry& entry = m_entries[index];
            if (isSelectedOnly && !m_selectedSequences.contains(entry.m_sequence)) {
                continue;
            }
            text += ToLevelPrefix(entry.m_level);
            text += entry.m_text;
            text += '\n';
            ++lineCount;
        }
        if (lineCount == 0) {
            return;
        }
        ImGui::SetClipboardText(text.c_str());
        m_lastCopyTime = ImGui::GetTime();
        m_lastCopyLineCount = lineCount;
    }

    void LogPanel::Show() {
        if (!m_isEnabled) {
            CollectWithoutWindow();
            return;
        }
        // 窓を出していない間（ほかのタブの裏など）も写して数える（溜めの容量を越えて取りこぼさないように）
        // 窓を出さずに写した行（CollectWithoutWindow）も、このフレームの新しい行として扱う（いちばん下を見ていたら、新しい行まで送る）
        const bool hasCopiedEntries = CopyNewEntries();
        const bool hasNewEntries = hasCopiedEntries || m_hasUnshownNewEntries;
        m_hasUnshownNewEntries = false;
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        if (ImGui::Begin(SelectDebugText(language, "ログ###Log", "Log"), &m_isEnabled)) {
            // 上の帯: 重大度ごとに出すか（印。8c-2c）とその横の数、消す、全部コピー
            ShowLevelToggle(LogLevel::Info, m_infoCount, language);
            ImGui::SameLine();
            ShowLevelToggle(LogLevel::Warn, m_warnCount, language);
            ImGui::SameLine();
            ShowLevelToggle(LogLevel::Error, m_errorCount, language);
            ImGui::SameLine();
            if (ImGui::Button(SelectDebugText(language, "消す###Clear", "Clear"))) {
                m_entries.clear();
                m_selectedSequences.clear();
                m_infoCount = 0;
                m_warnCount = 0;
                m_errorCount = 0;
            }
            // 出す行は、チェックと「消す」の後に作る（このフレームの「全部コピー」と行の所が、同じ行を見る）
            CollectShownEntries();
            ImGui::SameLine();
            if (ImGui::Button(SelectDebugText(language, "全部コピー###Copy all", "Copy all"))) {
                CopyToClipboard(false);
            }
            // コピーしてから 2 秒の間、コピーした行の数を出す（コピーの元は、このボタン、Ctrl + C、右クリックのメニュー）
            if (m_lastCopyTime >= 0.0 && ImGui::GetTime() - m_lastCopyTime < kCopiedMessageSeconds) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s %zu %s", SelectDebugText(language, "コピーした:", "Copied:"), m_lastCopyLineCount, SelectDebugText(language, "行", "lines"));
            }
            ImGui::Separator();
            if (ImGui::BeginChild("Lines", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
                ShowLines(hasNewEntries, language);
            }
            ImGui::EndChild();
        }
        ImGui::End();
    }

    void LogPanel::CollectWithoutWindow() {
        const bool hasCopiedEntries = CopyNewEntries();
        m_hasUnshownNewEntries = m_hasUnshownNewEntries || hasCopiedEntries;
    }

    void LogPanel::ShowLevelToggle(LogLevel level, std::size_t count, DebugLanguage language) {
        // 印の ID は英語で、数で変わらない（FW12-DBG-002）。数は「消す」からの行の数で、Warn と Error は 1 以上なら行の色で出す
        EditorIcon icon = EditorIcon::LogInfo;
        const char* id = "ShowInfo";
        const char* name = "Info";
        const ImVec4* countColor = nullptr;
        if (level == LogLevel::Warn) {
            icon = EditorIcon::LogWarn;
            id = "ShowWarn";
            name = "Warn";
            countColor = count > 0 ? &kWarnColor : nullptr;
        }
        else if (level == LogLevel::Error) {
            icon = EditorIcon::LogError;
            id = "ShowError";
            name = "Error";
            countColor = count > 0 ? &kErrorColor : nullptr;
        }
        bool& isShown = m_isLevelShown[ToIndex(level)];
        const std::string tooltip = language == DebugLanguage::Japanese ? std::format("{} の行を出す（押すと、出す・隠すを替える）", name)
                                                                        : std::format("Show {} lines (click to toggle)", name);
        if (EditorIconButton(*m_icons, id, icon, name, tooltip.c_str(), EditorIconButtonOptions{ isShown, true })) {
            isShown = !isShown;
        }
        ImGui::SameLine(0.0f, kLevelCountSpacing);
        ImGui::AlignTextToFramePadding();
        if (countColor != nullptr) {
            ImGui::TextColored(*countColor, "%zu", count);
        }
        else {
            ImGui::Text("%zu", count);
        }
    }

    void LogPanel::ShowLines(bool hasNewEntries, DebugLanguage language) {
        // 一番下にいたか（新しい行を足す前に見る。上へ巻き戻している間は、新しい行が来ても送らない）
        const bool wasAtBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
        // 行は ImGui の複数選択で選ぶ（ImGui に渡す番号は出す行の中の番号で、選んだ行は連番で覚える）。Esc で外す形は使わない（Esc はゲームの「終わる」にも届くため）
        const int shownCount = static_cast<int>(m_shownIndices.size());
        constexpr ImGuiMultiSelectFlags kSelectFlags = ImGuiMultiSelectFlags_BoxSelect1d | ImGuiMultiSelectFlags_ClearOnClickVoid;
        ImGuiMultiSelectIO* selectIo = ImGui::BeginMultiSelect(kSelectFlags, static_cast<int>(m_selectedSequences.size()), shownCount);
        ApplySelectionRequests(*selectIo, m_entries, m_shownIndices, m_selectedSequences);
        // 見えている行だけを描く（1,000 行でも重くならないように）。範囲を選ぶ元の行は、見えていなくても出す（ImGui の複数選択の決まり）
        ImGuiListClipper clipper;
        clipper.Begin(shownCount);
        if (selectIo->RangeSrcItem >= 0 && selectIo->RangeSrcItem < shownCount) {
            clipper.IncludeItemByIndex(static_cast<int>(selectIo->RangeSrcItem));
        }
        const float lineHeight = ImGui::GetTextLineHeight();
        const ImU32 infoColor = ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 warnColor = ImGui::GetColorU32(kWarnColor);
        const ImU32 errorColor = ImGui::GetColorU32(kErrorColor);
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const LogEntry& entry = m_entries[m_shownIndices[static_cast<std::size_t>(row)]];
                const char* const textBegin = entry.m_text.c_str();
                const char* const textEnd = textBegin + entry.m_text.size();
                // 行の幅いっぱい（長い行は字の幅まで。横のスクロールの幅になる）を選べる所にし、字はその上に重ねて描く
                // （ラベルに文を渡すと、## を含む行で字が欠け、同じ文の行で ID がぶつかるため。ID は連番から作る）
                const ImVec2 rowPosition = ImGui::GetCursorScreenPos();
                const float rowWidth = std::max(ImGui::CalcTextSize(textBegin, textEnd).x, ImGui::GetContentRegionAvail().x);
                ImGui::PushID(static_cast<int>(static_cast<std::uint32_t>(entry.m_sequence)));
                ImGui::SetNextItemSelectionUserData(row);
                ImGui::Selectable("##Line", m_selectedSequences.contains(entry.m_sequence), ImGuiSelectableFlags_None, ImVec2(rowWidth, lineHeight));
                ImGui::PopID();
                const ImU32 color = entry.m_level == LogLevel::Warn ? warnColor : (entry.m_level == LogLevel::Error ? errorColor : infoColor);
                ImGui::GetWindowDrawList()->AddText(rowPosition, color, textBegin, textEnd);
            }
        }
        clipper.End();
        selectIo = ImGui::EndMultiSelect();
        ApplySelectionRequests(*selectIo, m_entries, m_shownIndices, m_selectedSequences);
        if (hasNewEntries && wasAtBottom) {
            ImGui::SetScrollHereY(1.0f);
        }
        // Ctrl + C で、選んだ行をコピーする（行の所にフォーカスがあるときだけ）
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C)) {
            CopyToClipboard(true);
        }
        // 行の所にフォーカスがあって Ctrl を押している間は、次のフレームからキーをゲームに渡さない（io.WantCaptureKeyboard を立てる。DebugImGuiSystem::IsCapturingKeyboard
        // が読む）。Ctrl + C の C が DemoScene の跳ねる見本に、Ctrl + A の A がカメラの操作に届かないように（Ctrl と同じフレームに押したキーは、まだゲームに届く）
        if (ImGui::IsWindowFocused() && ImGui::GetIO().KeyCtrl) {
            ImGui::SetNextFrameWantCaptureKeyboard(true);
        }
        // 右クリックのメニュー（行の上で押すと、その行が選ばれていなければ選んでから開く。ImGui の複数選択の既定）
        if (ImGui::BeginPopupContextWindow("LinesMenu")) {
            if (ImGui::MenuItem(SelectDebugText(language, "選んだ行をコピー###Copy selected lines", "Copy selected lines"), "Ctrl+C", false, HasShownSelection())) {
                CopyToClipboard(true);
            }
            if (ImGui::MenuItem(SelectDebugText(language, "全部コピー###Copy all", "Copy all"), nullptr, false, !m_shownIndices.empty())) {
                CopyToClipboard(false);
            }
            ImGui::Separator();
            if (ImGui::MenuItem(SelectDebugText(language, "選択を外す###Clear selection", "Clear selection"), nullptr, false, !m_selectedSequences.empty())) {
                m_selectedSequences.clear();
            }
            ImGui::EndPopup();
        }
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
