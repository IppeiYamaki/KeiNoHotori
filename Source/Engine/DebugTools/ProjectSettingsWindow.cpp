#include "Engine/DebugTools/ProjectSettingsWindow.h"

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/Platform/Audio/AudioSystem.h"
#include "Engine/Platform/InputActions.h"
#include "Engine/Platform/Time.h"
#include "Engine/Platform/Window.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Scene/QualitySettings.h"
#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/Vector2.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        constexpr float kCategoryListWidth = 120.0f;             ///< 左の分類の一覧の幅（倍率 1 の画素）
        constexpr ImVec2 kFirstWindowSize(640.0f, 420.0f);       ///< 初めて出すときの窓の大きさ（倍率 1 の画素）

        /// @brief 分類の名前（FW12-DBG-002 の形）。
        [[nodiscard]] const char* GetCategoryLabel(ProjectSettingsWindow::Category category, DebugLanguage language) {
            switch (category) {
            case ProjectSettingsWindow::Category::Input: return SelectDebugText(language, "入力###Input", "Input");
            case ProjectSettingsWindow::Category::Audio: return SelectDebugText(language, "音###Audio", "Audio");
            case ProjectSettingsWindow::Category::Time: return SelectDebugText(language, "時間###Time", "Time");
            case ProjectSettingsWindow::Category::Display: return SelectDebugText(language, "画面###Display", "Display");
            case ProjectSettingsWindow::Category::Quality: return SelectDebugText(language, "品質###Quality", "Quality");
            }
            return "?";
        }

        constexpr std::array<ProjectSettingsWindow::Category, 5> kCategories{ ProjectSettingsWindow::Category::Input, ProjectSettingsWindow::Category::Audio,
            ProjectSettingsWindow::Category::Time, ProjectSettingsWindow::Category::Display, ProjectSettingsWindow::Category::Quality };

        /// @brief 操作の値の文字（Button は 押している / 押された / 離された、Axis1D は数、Axis2D は 2 つの数）を出す。
        void ShowInputActionValue(const InputActions& actions, InputActionId action, DebugLanguage language) {
            switch (actions.GetActionKind(action)) {
            case InputActionKind::Button:
                if (actions.IsPressed(action)) {
                    ImGui::TextUnformatted(SelectDebugText(language, "押された", "pressed"));
                }
                else if (actions.IsReleased(action)) {
                    ImGui::TextUnformatted(SelectDebugText(language, "離された", "released"));
                }
                else if (actions.IsDown(action)) {
                    ImGui::TextUnformatted(SelectDebugText(language, "押している", "down"));
                }
                else {
                    ImGui::TextUnformatted("-");
                }
                break;
            case InputActionKind::Axis1D:
                ImGui::Text("%.2f", actions.GetAxis(action));
                break;
            case InputActionKind::Axis2D: {
                const Vector2 value = actions.GetAxis2D(action);
                ImGui::Text("(%.2f, %.2f)", value.x, value.y);
                break;
            }
            }
        }

        /// @brief 音量の欄（0〜1。書式は小数 2 桁）。ドラッグした値も Ctrl+クリックで打った値も 0〜1 に収め（AlwaysClamp）、打った nan は捨てる
        ///        （AlwaysClamp は nan を収めない。範囲の外か nan を AudioSystem のセッターに渡すと、アサートで止まる）。
        /// @return 音量を直したら true
        [[nodiscard]] bool EditVolume(const char* label, float& volume) {
            float edited = volume;
            if (!ImGui::SliderFloat(label, &edited, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp) || !std::isfinite(edited)) {
                return false;
            }
            volume = edited;
            return true;
        }
    } // namespace

    ProjectSettingsWindow::ProjectSettingsWindow(DebugImGuiSystem& imGuiSystem, ProjectSettingsTargets targets) : m_imGuiSystem(&imGuiSystem), m_targets(std::move(targets)) {}

    void ProjectSettingsWindow::SetEnabled(bool isEnabled) {
        m_isFocusRequested = isEnabled && !m_isEnabled;
        m_isEnabled = isEnabled;
    }

    void ProjectSettingsWindow::Show() {
        if (!m_isEnabled) {
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        const float scale = m_imGuiSystem->GetDpiScale();
        // 初めて出すときは画面の真ん中に浮かせる（既定の配置の節に入れない。Unity の Project Settings と同じ）
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f, viewport->WorkPos.y + viewport->WorkSize.y * 0.5f), ImGuiCond_FirstUseEver,
            ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(kFirstWindowSize.x * scale, kFirstWindowSize.y * scale), ImGuiCond_FirstUseEver);
        if (m_isFocusRequested) {
            ImGui::SetNextWindowFocus();
            m_isFocusRequested = false;
        }
        const std::string title = std::string(SelectDebugText(language, "プロジェクトの設定", "Project Settings")) + "###" + kWindowId;
        if (ImGui::Begin(title.c_str(), &m_isEnabled)) {
            // 左: 分類の一覧
            if (ImGui::BeginChild("##Categories", ImVec2(kCategoryListWidth * scale, 0.0f), ImGuiChildFlags_Borders)) {
                for (const Category category : kCategories) {
                    if (ImGui::Selectable(GetCategoryLabel(category, language), m_category == category)) {
                        m_category = category;
                    }
                }
            }
            ImGui::EndChild();
            ImGui::SameLine();
            // 右: 選んだ分類の中身
            if (ImGui::BeginChild("##Contents", ImVec2(0.0f, 0.0f))) {
                ImGui::SeparatorText(GetCategoryLabel(m_category, language));
                switch (m_category) {
                case Category::Input: ShowInput(); break;
                case Category::Audio: ShowAudio(); break;
                case Category::Time: ShowTime(); break;
                case Category::Display: ShowDisplay(); break;
                case Category::Quality: ShowQuality(); break;
                }
            }
            ImGui::EndChild();
        }
        ImGui::End();
    }

    void ProjectSettingsWindow::ShowInput() {
        // 入力の操作（8a の見本）: 組ごとの有効のチェックと、操作ごとの値と割り当て、割り当てを「変える」のボタン。割り当ては 1 行に 1 本。文字（DescribeBinding）は英語。
        // 「変える」を押すと、次に押したキー・マウスのボタン・パッドのボタンに置き換わる（Esc で取り消し）。聞いている間は、全部の操作が効かない。組の名前と操作の名前は
        // Game のコードの定数なので訳さない
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        InputActions& actions = *m_targets.m_inputActions;
        // 日本語入力（9e4b）: ゲームの窓は IME を外し、字の入力の欄を使っている間だけ結び付ける（手の確かめの助け）
        ImGui::TextUnformatted(m_targets.m_window->IsImeEnabled()
                ? SelectDebugText(language, "日本語入力（IME）: 結び付けている（字の入力の欄を使っている間）", "IME: enabled (while a text field is in use)")
                : SelectDebugText(language, "日本語入力（IME）: 外している（日本語入力が on でも、キーはゲームに届く）", "IME: disabled (keys reach the game even when the IME is on)"));
        if (actions.IsListening()) {
            ImGui::TextUnformatted(SelectDebugText(language, "キーかボタンを押してください（Esc で取り消し）", "Press a key or a button (Esc to cancel)"));
            ImGui::SameLine();
            if (ImGui::SmallButton(SelectDebugText(language, "取り消す###Cancel", "Cancel"))) {
                actions.CancelListening();
            }
        }
        constexpr ImGuiTableFlags kTableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit;
        for (std::size_t mapIndex = 0; mapIndex < actions.GetMapCount(); ++mapIndex) {
            const InputActionMapId map{ static_cast<std::uint32_t>(mapIndex) };
            ImGui::PushID(static_cast<int>(mapIndex));
            bool isMapEnabled = actions.IsMapEnabled(map);
            if (ImGui::Checkbox(std::string(actions.GetMapName(map)).c_str(), &isMapEnabled)) {
                actions.SetMapEnabled(map, isMapEnabled);
            }
            if (ImGui::BeginTable("##InputActions", 3, kTableFlags)) {
                ImGui::TableSetupColumn(SelectDebugText(language, "操作###Action", "Action"));
                ImGui::TableSetupColumn(SelectDebugText(language, "値###Value", "Value"));
                ImGui::TableSetupColumn(SelectDebugText(language, "割り当て###Bindings", "Bindings"), ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();
                for (std::size_t actionIndex = 0; actionIndex < actions.GetActionCount(); ++actionIndex) {
                    const InputActionId action{ static_cast<std::uint32_t>(actionIndex) };
                    if (!(actions.GetActionMap(action) == map)) {
                        continue;
                    }
                    ImGui::PushID(static_cast<int>(actionIndex));
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    const std::string_view actionName = actions.GetActionName(action);
                    ImGui::TextUnformatted(actionName.data(), actionName.data() + actionName.size());
                    ImGui::TableNextColumn();
                    ShowInputActionValue(actions, action, language);
                    ImGui::TableNextColumn();
                    for (std::size_t bindingIndex = 0; bindingIndex < actions.GetBindingCount(action); ++bindingIndex) {
                        ImGui::PushID(static_cast<int>(bindingIndex));
                        ImGui::TextUnformatted(DescribeBinding(actions.GetBinding(action, bindingIndex)).c_str());
                        ImGui::SameLine();
                        if (ImGui::SmallButton(SelectDebugText(language, "変える###Rebind", "Rebind"))) {
                            actions.ListenForNextBinding(action, bindingIndex);
                        }
                        ImGui::PopID();
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::PopID();
        }
    }

    void ProjectSettingsWindow::ShowAudio() {
        // 主、BGM、効果音の音量（0〜1）。settings.json に残る
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        AudioSystem& audioSystem = *m_targets.m_audioSystem;
        if (!audioSystem.IsInitialized()) {
            ImGui::TextUnformatted(SelectDebugText(language, "音の機器が無いので、音は鳴りません", "No audio device; sounds are not played"));
        }
        float masterVolume = audioSystem.GetMasterVolume();
        if (EditVolume(SelectDebugText(language, "主の音量###Master volume", "Master volume"), masterVolume)) {
            audioSystem.SetMasterVolume(masterVolume);
        }
        float musicVolume = audioSystem.GetBusVolume(AudioBus::Music);
        if (EditVolume(SelectDebugText(language, "BGM の音量###Music volume", "Music volume"), musicVolume)) {
            audioSystem.SetBusVolume(AudioBus::Music, musicVolume);
        }
        float effectsVolume = audioSystem.GetBusVolume(AudioBus::Effects);
        if (EditVolume(SelectDebugText(language, "効果音の音量###Effects volume", "Effects volume"), effectsVolume)) {
            audioSystem.SetBusVolume(AudioBus::Effects, effectsVolume);
        }
        ImGui::TextDisabled("%s", SelectDebugText(language, "settings.json に残る（終了時と「ファイル > 設定を保存」）", "Saved to settings.json (on exit and File > Save settings)"));
    }

    void ProjectSettingsWindow::ShowTime() {
        // 時間の倍率の欄と「1 に戻す」のボタン、倍率あり・なしの経過時間。倍率は保存しない。ImGui は自分で時間を測るので、倍率 0 でも窓は動く
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        // 0〜2 に収め、打った nan は捨てる（EditVolume と同じ形。SetTimeScale は 0 より小さい値を 0 にする）
        float timeScale = Time::GetTimeScale();
        if (ImGui::SliderFloat(SelectDebugText(language, "倍率###Time scale", "Time scale"), &timeScale, 0.0f, 2.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp) &&
            std::isfinite(timeScale)) {
            Time::SetTimeScale(timeScale);
        }
        if (ImGui::Button(SelectDebugText(language, "1 に戻す###Reset time scale", "Reset time scale"))) {
            Time::SetTimeScale(1.0f);
        }
        ImGui::Text("%s: %.2f ms  %s: %.2f ms", SelectDebugText(language, "倍率あり", "Scaled"), Time::GetDeltaTime() * 1000.0f, SelectDebugText(language, "倍率なし", "Unscaled"),
            Time::GetUnscaledDeltaTime() * 1000.0f);
        ImGui::TextDisabled("%s", SelectDebugText(language, "倍率は保存しない", "The time scale is not saved"));
    }

    void ProjectSettingsWindow::ShowDisplay() {
        // 全画面と VSync の切り替え、窓の大きさの選び、今の大きさと拡大率（8d）。窓の大きさの選びは、全画面と最大化の間は押せない
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        bool isFullscreen = m_targets.m_isFullscreen();
        if (ImGui::Checkbox(SelectDebugText(language, "全画面（F11、Alt+Enter）###Fullscreen (F11, Alt+Enter)", "Fullscreen (F11, Alt+Enter)"), &isFullscreen)) {
            m_targets.m_setFullscreen(isFullscreen);
        }
        bool isVSyncEnabled = m_targets.m_isVSyncEnabled();
        if (ImGui::Checkbox("VSync", &isVSyncEnabled)) {
            m_targets.m_setVSyncEnabled(isVSyncEnabled);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", m_targets.m_isTearingSupported() ? SelectDebugText(language, "（切ると、画面の更新を待たずに出す）", "(off: presents without waiting for the display)")
                                                                   : SelectDebugText(language, "（この PC はティアリングを許す旗が使えない）", "(tearing is not supported on this PC)"));
        // VSync のときに書き換えの何回に 1 回出すか（自動は、間に合わない間だけ 2 回に 1 回にして、画面に出る長さをそろえる）。VSync を切っている間は押せない
        ImGui::BeginDisabled(!isVSyncEnabled);
        int presentMode = m_targets.m_getPresentIntervalMode();
        const char* const presentModes[] = { SelectDebugText(language, "自動", "Auto"), SelectDebugText(language, "毎回の書き換え", "Every refresh"),
            SelectDebugText(language, "2 回に 1 回", "Every second refresh") };
        ImGui::SetNextItemWidth(220.0f * m_imGuiSystem->GetDpiScale());
        if (ImGui::Combo(SelectDebugText(language, "フレームの速さをそろえる###Frame pacing", "Frame pacing"), &presentMode, presentModes, IM_ARRAYSIZE(presentModes))) {
            m_targets.m_setPresentIntervalMode(presentMode);
        }
        ImGui::EndDisabled();
        const unsigned int refreshRate = m_targets.m_getDisplayRefreshRate();
        const std::uint32_t interval = m_targets.m_getPresentInterval();
        if (refreshRate != 0) {
            ImGui::TextDisabled(SelectDebugText(language, "今: %u 回に 1 回（画面 %u Hz → %.0f fps まで）", "Now: every %u refresh(es) (display %u Hz, up to %.0f fps)"), interval,
                refreshRate, static_cast<double>(refreshRate) / static_cast<double>(interval));
        }
        else {
            ImGui::TextDisabled(SelectDebugText(language, "今: %u 回に 1 回（画面の Hz が取れない）", "Now: every %u refresh(es) (display rate unknown)"), interval);
        }
        const Window& window = *m_targets.m_window;
        ImGui::TextUnformatted(SelectDebugText(language, "窓の大きさ（クライアント領域の画素）:", "Window size (client pixels):"));
        constexpr std::array<std::array<int, 2>, 3> kSizes = { { { 1280, 720 }, { 1600, 900 }, { 1920, 1080 } } };
        ImGui::BeginDisabled(window.IsFullscreen() || window.IsMaximized());
        for (std::size_t i = 0; i < kSizes.size(); ++i) {
            if (i > 0) {
                ImGui::SameLine();
            }
            const std::string label = std::format("{} x {}", kSizes[i][0], kSizes[i][1]);
            if (ImGui::Button(label.c_str())) {
                static_cast<void>(m_targets.m_setWindowClientSize(kSizes[i][0], kSizes[i][1]));
            }
        }
        ImGui::EndDisabled();
        ImGui::Text("%s: %d x %d", SelectDebugText(language, "今のクライアント領域", "Client area now"), window.GetClientWidth(), window.GetClientHeight());
        ImGui::Text("%s: %.0f%% (DPI %u)", SelectDebugText(language, "拡大率", "Display scale"), static_cast<double>(window.GetDpiScale() * 100.0f), window.GetDpi());
        int monitorWidth = 0;
        int monitorHeight = 0;
        if (window.TryGetMonitorSize(monitorWidth, monitorHeight)) {
            ImGui::Text("%s: %d x %d", SelectDebugText(language, "窓のある画面", "Display size"), monitorWidth, monitorHeight);
        }
        ImGui::TextDisabled("%s", SelectDebugText(language, "全画面・最大化・窓の大きさ・VSync は settings.json に残る（終了時と「ファイル > 設定を保存」）",
                                      "Fullscreen, maximized, window size and VSync are kept in settings.json (on exit and File > Save settings)"));
    }

    void ProjectSettingsWindow::ShowQuality() {
        // 場面の的の多重サンプル（MSAA）の 1 画素のサンプルの数（9aa）と、LOD の品質の偏り（DOD-2a の ③）。この GPU が場面の的の形式で扱えない数は選べない。
        // 選んだ数と偏りは、settings.json の graphics.msaa と graphics.lodBias に残る
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        RenderSystem& renderSystem = *m_targets.m_renderSystem;
        ImGui::TextUnformatted(SelectDebugText(language, "MSAA（場面の的の 1 画素のサンプルの数。1x は MSAA なし）:", "MSAA (samples per pixel of the scene target; 1x is off):"));
        constexpr std::array<const char*, RenderSystem::kMsaaSampleCounts.size()> kLabels = { "1x", "2x", "4x", "8x" };
        const std::uint32_t current = renderSystem.GetMsaaSampleCount();
        for (std::size_t i = 0; i < RenderSystem::kMsaaSampleCounts.size(); ++i) {
            const std::uint32_t sampleCount = RenderSystem::kMsaaSampleCounts[i];
            if (i > 0) {
                ImGui::SameLine();
            }
            ImGui::BeginDisabled(!renderSystem.IsMsaaSampleCountSupported(sampleCount));
            if (ImGui::RadioButton(kLabels[i], current == sampleCount) && current != sampleCount) {
                renderSystem.SetMsaaSampleCount(sampleCount);
            }
            ImGui::EndDisabled();
        }
        ImGui::TextDisabled("%s", SelectDebugText(language, "settings.json の graphics.msaa に残る（終了時と「ファイル > 設定を保存」）。この GPU で扱えない数は選べない",
                                      "Saved to graphics.msaa in settings.json (on exit and File > Save settings). Counts this GPU cannot use are disabled"));
        float lodBias = m_targets.m_getLodBias();
        if (ImGui::SliderFloat(SelectDebugText(language, "LOD の偏り（小さいほど早く粗い段）###LOD bias", "LOD bias (smaller = coarser levels sooner)"), &lodBias, QualitySettings::kMinLodBias,
                QualitySettings::kMaxLodBias, "%.2f", ImGuiSliderFlags_Logarithmic)) {
            m_targets.m_setLodBias(lodBias);
        }
        ImGui::TextDisabled("%s", SelectDebugText(language, "settings.json の graphics.lodBias に残る（終了時と「ファイル > 設定を保存」）",
                                      "Saved to graphics.lodBias in settings.json (on exit and File > Save settings)"));
        ImGui::TextDisabled("%s", SelectDebugText(language, "材質の値を色で見る表示は、Game と Scene の窓の上の帯の「表示」で選ぶ（窓ごと）",
                                      "Material debug views are in the View menu at the top of the Game and Scene windows (per window)"));
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
