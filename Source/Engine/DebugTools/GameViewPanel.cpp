#include "Engine/DebugTools/GameViewPanel.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/DebugTools/EditorIconWidgets.h"
#include "Engine/DebugTools/EditorIcons.h"
#include "Engine/DebugTools/GameViewState.h"
#include "Engine/DebugTools/ViewModeMenu.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Platform/Audio/AudioSystem.h"
#include "Engine/Platform/Time.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Scene/Components/LodGroup.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        constexpr float kStatsMargin = 8.0f;                            ///< Stats の地の、絵の左上からの隙間（画素）
        constexpr float kStatsPadding = 6.0f;                           ///< Stats の地の内側の余白（画素）
        constexpr float kStatsRounding = 4.0f;                          ///< Stats の地の角の丸み（画素）
        constexpr ImU32 kStatsBackgroundColor = IM_COL32(0, 0, 0, 160); ///< Stats の地（半透明の黒）
        constexpr ImU32 kStatsTextColor = IM_COL32(255, 255, 255, 255); ///< Stats の字（白）

        /// @brief 上の帯の「撮る大きさ」の選び（0 は自由 = 窓の中身の大きさ）。
        struct CaptureSize {
            const char* m_label;
            int m_width;
            int m_height;
        };
        constexpr std::array<CaptureSize, 2> kCaptureSizes = { { { "1280 x 720", 1280, 720 }, { "1920 x 1080", 1920, 1080 } } };

        /// @brief 最大表示の間に絵を出す窓の名前（見える題は無い。imgui.ini に残さない。ドッキングした「ゲーム###Game」の窓とは別の窓）。
        constexpr const char* kMaximizedWindowName = "##GameMaximized";
        /// @brief 最大表示の間に絵を出す窓の旗（題・枠の操作・ドッキング・保存・スクロールを外す）。
        constexpr ImGuiWindowFlags kMaximizedWindowFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                                           ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                                                           ImGuiWindowFlags_NoScrollWithMouse;
        /// @brief imgui.ini の自前の節（[FW12Editor][GameView]）の組の名前と、「再生のとき」の選びの名前。
        constexpr std::string_view kEditorEntry = "GameView";
        constexpr std::string_view kPlayViewKey = "PlayView";

        /// @brief 「再生のとき」の選びの字（PlayViewMode の順。日本語と英語。ID は英語にそろえる。FW12-DBG-002）。
        constexpr std::array<std::array<const char*, 2>, static_cast<std::size_t>(PlayViewMode::Count)> kPlayViewLabels = { {
            { "前に出す###Play Focused", "Play Focused" },
            { "最大表示###Play Maximized", "Play Maximized" },
            { "そのまま###Play Unfocused", "Play Unfocused" },
        } };
    } // namespace

    const char* GameViewPanel::GetWindowTitle(DebugLanguage language, bool isSceneDirty) {
        if (isSceneDirty) {
            return SelectDebugText(language, "ゲーム *###Game", "Game *###Game");
        }
        return SelectDebugText(language, "ゲーム###Game", "Game");
    }

    GameViewPanel::GameViewPanel(DebugImGuiSystem& imGuiSystem, RenderSystem& renderSystem, const EditorIcons& icons, AudioSystem& audioSystem, GameViewState& state)
        : m_imGuiSystem(&imGuiSystem), m_renderSystem(&renderSystem), m_icons(&icons), m_audioSystem(&audioSystem), m_state(&state) {
        // 既定の配置では真ん中、4 列の配置では左の列の上（imgui.ini にこの窓が無い起動では、DebugImGuiSystem が一度だけ選んでいる配置を作る。9l）
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::Center);
    }

    bool GameViewPanel::HandleInput() {
        // imgui.ini に残した「再生のとき」の選びを、最初の 1 回だけ当てる（imgui.ini は最初の ImGui::NewFrame で読まれる。知らない名前は既定のまま）
        if (!m_hasAppliedSavedSettings && m_imGuiSystem->HasLoadedIniSettings()) {
            m_hasAppliedSavedSettings = true;
            if (const std::optional<std::string> saved = m_imGuiSystem->FindEditorValue(kEditorEntry, kPlayViewKey)) {
                if (const std::optional<PlayViewMode> mode = FindPlayViewMode(*saved)) {
                    m_state->SetPlayViewMode(*mode);
                }
            }
        }
        // Shift + Space: 最大表示の切り替え（入力欄を使っている間は効かない。どの窓が前でも効く。キーは ImGui の io から読む。頼みは次のフレームの頭で効く）
        const ImGuiIO& io = ImGui::GetIO();
        if (!io.WantTextInput && io.KeyShift && !io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
            m_state->RequestToggleMaximized();
            return true;
        }
        return false;
    }

    void GameViewPanel::Show(const RenderQueue& queue, bool isMaximized, bool areBarsHidden) {
        // 途中の的を窓いっぱいに出す頼みは、窓が見えて中身の大きさが決まったフレームだけ入れ直す（見えない間は写さない）
        m_renderSystem->SetDebugTargetViewRequest(DebugTargetViewRequest{}, DebugTargetViewChannel::GameView);
        m_contentWidth = 0;
        m_contentHeight = 0;
        m_isImageVisible = false;
        bool isImageHovered = false;
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        // Stats の FPS のために、フレームの時間を毎フレームためる（Stats を出していない間も。出したときに、すぐ平均が出るように。0 のフレームは入れない）
        const float deltaSeconds = Time::GetUnscaledDeltaTime();
        if (deltaSeconds > 0.0f) {
            m_frameSeconds.Push(static_cast<double>(deltaSeconds));
        }
        // 絵を窓の端まで出す（余白を 0 にし、はみ出した分でスクロールさせない）。ID は ### の後ろの英語（FW12-DBG-002）
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        bool isVisible = false;
        if (isMaximized) {
            // 最大表示: ドッキングした「ゲーム###Game」の窓は出さず（元の節に残る）、保存しない別の窓を、画面の作業領域（一番上の帯の下。帯も隠すフレームは
            // 画面の全体）いっぱいに出す。入ったフレームは前に出す（前に出ていた窓のフォーカスを移す）
            m_isFocusRequested = false;
            const ImGuiViewport* const viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(viewport->WorkPos);
            ImGui::SetNextWindowSize(viewport->WorkSize);
            if (!m_wasMaximized) {
                ImGui::SetNextWindowFocus();
            }
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
            isVisible = ImGui::Begin(kMaximizedWindowName, nullptr, kMaximizedWindowFlags);
            ImGui::PopStyleVar(2);
        }
        else {
            // 再生に入ったフレーム（8c-2b）は、この窓を前に出す（同じ場所のほかのタブの裏にあれば、このタブを前にする）
            if (m_isFocusRequested) {
                ImGui::SetNextWindowFocus();
                m_isFocusRequested = false;
            }
            isVisible = ImGui::Begin(GetWindowTitle(language, m_isSceneDirty), nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        }
        m_wasMaximized = isMaximized;
        ImGui::PopStyleVar();
        if (isVisible) {
            // 上の帯（Stats、Gizmos、音を消す（8c-2c）、最大表示、帯も隠す、再生のとき、撮る大きさ）。中身の大きさは帯の下の残り。最大表示で帯も隠すフレームは出さない
            if (!(isMaximized && areBarsHidden)) {
                ShowToolbar(language, isMaximized);
            }
            const ImVec2 available = ImGui::GetContentRegionAvail();
            // 窓の大きさのうち絵の場所でない分（タブの行と上の帯）を知らせる（4 列の配置で、絵の場所を 16:9 にする幅を求めるのに使う。9l）
            if (!isMaximized) {
                const ImVec2 windowSize = ImGui::GetWindowSize();
                m_imGuiSystem->SetViewChrome(DebugDockArea::Center, DebugViewChrome{ windowSize.x - available.x, windowSize.y - available.y });
            }
            m_contentWidth = std::max(0, static_cast<int>(available.x));
            m_contentHeight = std::max(0, static_cast<int>(available.y));
            // 撮る大きさを決めていれば、出力に頼むのはその大きさ（窓が見えている間だけ。中身が 0 のフレームは頼まない）
            const bool isCaptureSizeFixed = m_captureSizeIndex > 0 && m_contentWidth > 0 && m_contentHeight > 0;
            if (isCaptureSizeFixed) {
                const CaptureSize& captureSize = kCaptureSizes[static_cast<std::size_t>(m_captureSizeIndex - 1)];
                m_contentWidth = captureSize.m_width;
                m_contentHeight = captureSize.m_height;
            }
            m_pointerScale = Vector2(1.0f, 1.0f);
            // 「表示」で選んだ途中の的を、中身の大きさ（撮る大きさを決めていればその大きさ）に比を保って収めて写す頼み（次の Draw で写す）
            if (m_debugTargetIndex >= 0 && static_cast<std::size_t>(m_debugTargetIndex) < m_renderSystem->GetDebugTargets().size() && m_contentWidth > 0 && m_contentHeight > 0) {
                DebugTargetViewRequest request;
                request.m_index = m_debugTargetIndex;
                request.m_exposure = m_targetExposure;
                request.m_depthRange = m_targetDepthRange;
                request.m_cubeFace = m_targetCubeFace;
                request.m_mipLevel = m_targetMipLevel;
                request.m_fitWidth = static_cast<std::uint32_t>(m_contentWidth);
                request.m_fitHeight = static_cast<std::uint32_t>(m_contentHeight);
                m_renderSystem->SetDebugTargetViewRequest(request, DebugTargetViewChannel::GameView);
            }
            if (const RenderTarget* const target = m_renderSystem->FindFinalTarget()) {
                // 的の大きさで描く（中身の大きさに合わせるのは次のフレームの頭。はみ出した分は窓が切る）
                const RenderTargetDesc& desc = target->GetDesc();
                ImVec2 shownSize(static_cast<float>(desc.m_width), static_cast<float>(desc.m_height));
                if (isCaptureSizeFixed && shownSize.x > 0.0f && shownSize.y > 0.0f && available.x > 0.0f && available.y > 0.0f) {
                    // 決めた大きさの的を、窓の中身に収まるように縮めて（拡大はしない）、真ん中に見せる
                    const float scale = std::min(1.0f, std::min(available.x / shownSize.x, available.y / shownSize.y));
                    shownSize = ImVec2(shownSize.x * scale, shownSize.y * scale);
                    const ImVec2 cursor = ImGui::GetCursorPos();
                    ImGui::SetCursorPos(ImVec2(cursor.x + std::max(0.0f, (available.x - shownSize.x) * 0.5f), cursor.y + std::max(0.0f, (available.y - shownSize.y) * 0.5f)));
                    m_pointerScale = Vector2(static_cast<float>(desc.m_width) / shownSize.x, static_cast<float>(desc.m_height) / shownSize.y);
                }
                // 途中の的を選んでいて、前のフレームに写せていれば、最後の的の場所に、その絵を比を保って真ん中に出す（場所と大きさ、マウスの座標は最後の的のまま）
                // （選び直した直後のフレームは、前に選んだ的の絵なので出さない）
                const RenderTarget* const viewImage = m_debugTargetIndex >= 0 && m_renderSystem->GetDebugTargetViewImageTarget(DebugTargetViewChannel::GameView) == m_debugTargetIndex
                    ? m_renderSystem->FindDebugTargetViewImage(DebugTargetViewChannel::GameView)
                    : nullptr;
                if (viewImage != nullptr && viewImage->GetDesc().m_width > 0 && viewImage->GetDesc().m_height > 0) {
                    ImGui::Dummy(shownSize);
                    const ImVec2 areaMin = ImGui::GetItemRectMin();
                    const RenderTargetDesc& imageDesc = viewImage->GetDesc();
                    const float fit = std::min(shownSize.x / static_cast<float>(imageDesc.m_width), shownSize.y / static_cast<float>(imageDesc.m_height));
                    const ImVec2 imageSize(static_cast<float>(imageDesc.m_width) * fit, static_cast<float>(imageDesc.m_height) * fit);
                    const ImVec2 imageMin(areaMin.x + (shownSize.x - imageSize.x) * 0.5f, areaMin.y + (shownSize.y - imageSize.y) * 0.5f);
                    ImGui::GetWindowDrawList()->AddImage(ImTextureRef(static_cast<ImTextureID>(viewImage->GetDisplaySrvGpuPointer())), imageMin,
                        ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y));
                }
                else {
                    ImGui::Image(ImTextureRef(static_cast<ImTextureID>(target->GetDisplaySrvGpuPointer())), shownSize);
                }
                // 絵の左上と大きさ（マウスの位置の原点とギズモの画面）と、絵の上にマウスがあるか（上にほかの窓やポップアップが重なれば外れる。ImGui::Image は ID を
                // 持たないので、窓を動かす ID が立っている間も外れない）
                const ImVec2 imageMin = ImGui::GetItemRectMin();
                m_imageOrigin = Vector2(imageMin.x, imageMin.y);
                // 絵の大きさは、見せている大きさ（ギズモの画面。縮めていなければ的の大きさと同じ）
                m_imageSize = Vector2(shownSize.x, shownSize.y);
                m_isImageVisible = true;
                isImageHovered = ImGui::IsItemHovered();
                // 絵の左上に Stats を重ねる（8c-2c。部品を置かないので、絵の上にマウスがあるかは変わらない）
                float overlayTop = m_imageOrigin.y;
                if (m_areStatsVisible) {
                    overlayTop = ShowStats(queue, language);
                }
                // その下に、Game が渡す説明の文を重ねる（撮影用の Scene の説明。問 D3 の A）。最大表示の間は重ねない（窓ごと撮る道具の絵に写さない。レーン P の頼み）
                if (m_overlayTextSource && m_isOverlayTextVisible && !isMaximized) {
                    if (const std::string overlayText = m_overlayTextSource(language); !overlayText.empty()) {
                        ShowOverlayText(overlayText, overlayTop);
                    }
                }
            }
            else {
                // 作り直しに失敗した（Error は RenderTarget が出してある。絵を出さないので、メインの視点は描かない。撮る頼み（F9）のフレームだけ、裏のバッファに描いて撮る。8c-2）
                ImGui::TextDisabled("%s", SelectDebugText(language, "最後の的がありません（ログの Error を見てください）", "No final target (see the Error in the log)"));
            }
        }
        ImGui::End();
        // 次のフレームのマウスとキーの行き先に使う（8c-1 の問 2。絵の上で押したボタンは、全部離すまでゲームの物）
        m_imGuiSystem->SetGameViewHovered(isImageHovered);
    }

    void GameViewPanel::ShowViewMode(DebugLanguage language) {
        const std::span<const DebugTargetEntry> targets = m_renderSystem->GetDebugTargets();
        if (m_debugTargetIndex >= static_cast<int>(targets.size())) {
            m_debugTargetIndex = -1; // 一覧が変わった（作り直し）
        }
        // 材質の値の表示は RenderSystem の値（撮影の Scene が一時的に替えた値も、そのまま出す）。途中の的を出している間は通常として出す
        // パストレース（PT0）は RenderSystem の値（1 度に 1 つの窓だけ。Scene の窓で選ぶと、こちらは通常に戻る）。選んでいる間は、材質の表示と途中の的を通常として出す
        const bool isPathTraced = m_renderSystem->GetPathTracedView() == RenderViewId::Main;
        const ViewModeSelection current{ m_debugTargetIndex >= 0 || isPathTraced ? MaterialDebugView::None : m_renderSystem->GetMaterialDebugView(), isPathTraced ? -1 : m_debugTargetIndex,
            isPathTraced };
        if (const std::optional<ViewModeSelection> chosen =
                ShowViewModeMenu("GameViewMode", current, m_renderSystem->GetDebugColorKeys(), targets, m_renderSystem->IsPathTraceAvailable(), language)) {
            m_renderSystem->SetMaterialDebugView(chosen->m_materialView);
            m_debugTargetIndex = chosen->m_debugTargetIndex;
            if (chosen->m_isPathTraced) {
                m_renderSystem->SetPathTracedView(RenderViewId::Main);
            }
            else if (isPathTraced) {
                m_renderSystem->SetPathTracedView(std::nullopt);
            }
        }
        if (m_renderSystem->GetPathTracedView() == RenderViewId::Main && m_renderSystem->GetPathTracePass() != nullptr) {
            ShowPathTraceStatus(*m_renderSystem->GetPathTracePass(), language);
            return;
        }
        if (m_debugTargetIndex < 0) {
            return;
        }
        // 途中の的の「調整」（途中の的の窓と同じ欄。行の動かない値（方式、形、ミップの数）だけで組む）
        const DebugTargetEntry& entry = targets[static_cast<std::size_t>(m_debugTargetIndex)];
        const bool hasSettings = entry.m_mode == DebugTargetViewMode::LinearColor || entry.m_mode == DebugTargetViewMode::Depth ||
            entry.m_shape == DebugTargetShape::CubeFaces || entry.m_mipCount > 1u;
        if (!hasSettings) {
            return;
        }
        ImGui::SameLine();
        if (ImGui::Button(SelectDebugText(language, "調整###TargetSettings", "Adjust###TargetSettings"))) {
            ImGui::OpenPopup("GameViewTargetSettings");
        }
        if (ImGui::BeginPopup("GameViewTargetSettings")) {
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
            if (entry.m_mode == DebugTargetViewMode::LinearColor) {
                ImGui::DragFloat(SelectDebugText(language, "表示の露出###Display exposure", "Display exposure"), &m_targetExposure, 0.01f, 0.0f, 64.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            }
            else if (entry.m_mode == DebugTargetViewMode::Depth) {
                ImGui::DragFloat(SelectDebugText(language, "表示の距離 (m)###Depth range (m)", "Depth range (m)"), &m_targetDepthRange, 0.5f, 0.5f, 10000.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
            }
            if (entry.m_shape == DebugTargetShape::CubeFaces) {
                m_targetCubeFace = std::clamp(m_targetCubeFace, 0, static_cast<int>(kDebugTargetCubeFaceCount) - 1);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(SelectDebugText(language, "面", "Face"));
                for (int face = 0; face < static_cast<int>(kDebugTargetCubeFaceCount); ++face) {
                    ImGui::SameLine();
                    ImGui::RadioButton(kDebugTargetCubeFaceNames[static_cast<std::size_t>(face)], &m_targetCubeFace, face);
                }
            }
            if (entry.m_mipCount > 1u) {
                const int maxMipLevel = static_cast<int>(entry.m_mipCount) - 1;
                m_targetMipLevel = std::clamp(m_targetMipLevel, 0, maxMipLevel);
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
                ImGui::SliderInt(SelectDebugText(language, "ミップ###Mip", "Mip"), &m_targetMipLevel, 0, maxMipLevel, "%d", ImGuiSliderFlags_AlwaysClamp);
            }
            ImGui::EndPopup();
        }
    }

    void GameViewPanel::ShowToolbar(DebugLanguage language, bool isMaximized) {
        // 表示（Unity の Draw Mode に当たる。材質の値と光と色分けの表示、途中の的を窓いっぱいに。保存しない）
        ShowViewMode(language);
        ImGui::SameLine();
        // 再生・停止・一時停止・1 フレーム進めるは、画面の一番上の帯（PlayModeToolbar。8c-2b）。ここの印と「撮る大きさ」は保存しない（「再生のとき」の選びだけ、
        // imgui.ini の自前の節に残す）
        // Stats（絵の左上に、FPS、フレームの時間、描く要求の数を重ねる）
        if (EditorIconButton(*m_icons, "Stats", EditorIcon::Stats, SelectDebugText(language, "統計", "Stats"),
                SelectDebugText(language, "絵の左上に、FPS、フレームの時間（CPU と GPU）、描く要求の数を出す", "Show FPS, frame times (CPU and GPU) and draw request counts over the image"),
                EditorIconButtonOptions{ m_areStatsVisible, true })) {
            m_areStatsVisible = !m_areStatsVisible;
        }
        ImGui::SameLine();
        // Gizmos（デバッグの線（当たりの形、選んだ物の軸など）を Game の窓に描くか。外すと、プレイヤーが見る絵だけにする。Scene の窓には、下の帯の印で別に出す。8c-2）
        if (EditorIconButton(*m_icons, "Gizmos", EditorIcon::DebugLines, SelectDebugText(language, "線", "Gizmos"),
                SelectDebugText(language, "この窓にデバッグの線（当たりの形、選んだ物の軸など）を出す（Scene の窓の「線」とは別）",
                    "Show debug lines (colliders, the selected object's axes, etc.) in this window (separate from the Scene window)"),
                EditorIconButtonOptions{ m_areDebugLinesVisible, true })) {
            m_areDebugLinesVisible = !m_areDebugLinesVisible;
        }
        // 説明（Game が渡す説明の文を絵の左上に重ねるか。文がある間だけ出す。問 D3 の A）
        if (m_overlayTextSource && !m_overlayTextSource(language).empty()) {
            ImGui::SameLine();
            ImGui::Checkbox(SelectDebugText(language, "説明###Overlay text", "Help"), &m_isOverlayTextVisible);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", SelectDebugText(language, "絵の左上に、場面の説明（キーと今の状態）を重ねる（F9 の写真には写らない）",
                                            "Show the scene help (keys and state) over the image (not captured by F9)"));
            }
        }
        ImGui::SameLine();
        // 音を消す（主の声だけを 0 にする。主の音量の値と設定は変えない）
        const bool isMuted = m_audioSystem->IsMuted();
        if (EditorIconButton(*m_icons, "Mute", isMuted ? EditorIcon::SoundOff : EditorIcon::SoundOn,
                isMuted ? SelectDebugText(language, "消音", "Muted") : SelectDebugText(language, "音", "Sound"),
                isMuted ? SelectDebugText(language, "音を消している（押すと鳴らす）", "Muted (click to unmute)")
                        : SelectDebugText(language, "音を消す（主の音量の値は変えない）", "Mute (the master volume value is kept)"),
                EditorIconButtonOptions{ isMuted, true })) {
            m_audioSystem->SetMuted(!isMuted);
        }
        ImGui::SameLine();
        // 最大表示（押すと、次のフレームから切り替わる。Shift + Space と同じ。再生・停止・一時停止のどれでも使える）
        if (EditorIconButton(*m_icons, "Maximize", EditorIcon::Maximize, SelectDebugText(language, "最大表示", "Maximize"),
                isMaximized ? SelectDebugText(language, "最大表示を戻す（Shift + Space）", "Restore the layout (Shift+Space)")
                            : SelectDebugText(language, "この絵を最大表示にする（Shift + Space）。ほかの窓を出さずに、窓の全体に出す",
                                  "Maximize this view (Shift+Space): show it over the whole window without the other panels"),
                EditorIconButtonOptions{ isMaximized, true })) {
            m_state->RequestToggleMaximized();
        }
        ImGui::SameLine();
        // 帯も隠す（最大表示の間、一番上の帯とこの帯も出さず、絵だけにする。録画と、画面ごとのスクリーンショット用。次のフレームから効く）
        const bool areBarsHiddenWhenMaximized = m_state->AreBarsHiddenWhenMaximized();
        if (EditorIconButton(*m_icons, "HideBars", EditorIcon::HideBars, SelectDebugText(language, "帯も隠す", "Hide bars"),
                SelectDebugText(language, "最大表示の間、一番上の帯とこの帯も隠して、絵だけにする（戻すのは Shift + Space。「再生のとき」の最大表示で入ったときは、Ctrl + P の停止でも戻る）",
                    "While maximized, also hide the top toolbar and this toolbar (restore with Shift+Space; when maximized by Play Maximized, stopping with Ctrl+P also restores)"),
                EditorIconButtonOptions{ areBarsHiddenWhenMaximized, true })) {
            m_state->SetBarsHiddenWhenMaximized(!areBarsHiddenWhenMaximized);
        }
        ImGui::SameLine();
        // 再生のとき（停止から再生に入ったときの、この窓の出し方。選びは imgui.ini の自前の節に残す。今の再生には効かず、次に再生に入ったときから効く）
        const auto selectPlayViewLabel = [language](PlayViewMode mode) {
            const std::array<const char*, 2>& labels = kPlayViewLabels[static_cast<std::size_t>(mode)];
            return SelectDebugText(language, labels[0], labels[1]);
        };
        const PlayViewMode currentPlayView = m_state->GetPlayViewMode();
        float playViewWidth = 0.0f;
        for (std::size_t i = 0; i < kPlayViewLabels.size(); ++i) {
            // ### の後ろ（ID）は出ないので、幅に数えない
            playViewWidth = std::max(playViewWidth, ImGui::CalcTextSize(selectPlayViewLabel(static_cast<PlayViewMode>(i)), nullptr, true).x);
        }
        ImGui::SetNextItemWidth(playViewWidth + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.0f);
        if (ImGui::BeginCombo(SelectDebugText(language, "再生のとき###Play view", "Play view"), selectPlayViewLabel(currentPlayView))) {
            for (std::size_t i = 0; i < kPlayViewLabels.size(); ++i) {
                const PlayViewMode mode = static_cast<PlayViewMode>(i);
                if (ImGui::Selectable(selectPlayViewLabel(mode), mode == currentPlayView) && mode != currentPlayView) {
                    m_state->SetPlayViewMode(mode);
                    m_imGuiSystem->SetEditorValue(kEditorEntry, kPlayViewKey, GetPlayViewModeName(mode));
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            ImGui::SetTooltip("%s", SelectDebugText(language,
                                         "停止から再生に入ったときの、この窓の出し方（imgui.ini に残る）\n前に出す: この窓のタブを前に出す\n最大表示: "
                                         "最大表示にし、停止で元の配置に戻す\nそのまま: 何もしない",
                                         "What this view does when play starts (kept in imgui.ini)\nPlay Focused: bring this tab to the front\nPlay Maximized: "
                                         "maximize, and restore the layout on stop\nPlay Unfocused: do nothing"));
        }
        ImGui::SameLine();
        // 撮る大きさ（F9 の PNG の大きさ。自由は窓の中身の大きさ。決めると、絵は縮めて見せる）
        const char* const freeLabel = SelectDebugText(language, "自由###Free", "Free");
        const char* const currentLabel = m_captureSizeIndex > 0 ? kCaptureSizes[static_cast<std::size_t>(m_captureSizeIndex - 1)].m_label : freeLabel;
        // 欄の幅は、いちばん長い選びの字と、右の矢印の分（字の大きさと Debug の画面の倍率に合う）
        ImGui::SetNextItemWidth(ImGui::CalcTextSize(kCaptureSizes.back().m_label).x + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.0f);
        if (ImGui::BeginCombo(SelectDebugText(language, "撮る大きさ###Capture size", "Capture size"), currentLabel)) {
            if (ImGui::Selectable(freeLabel, m_captureSizeIndex == 0)) {
                m_captureSizeIndex = 0;
            }
            for (std::size_t i = 0; i < kCaptureSizes.size(); ++i) {
                if (ImGui::Selectable(kCaptureSizes[i].m_label, m_captureSizeIndex == static_cast<int>(i) + 1)) {
                    m_captureSizeIndex = static_cast<int>(i) + 1;
                }
            }
            ImGui::EndCombo();
        }
    }

    float GameViewPanel::ShowStats(const RenderQueue& queue, DebugLanguage language) const {
        // FPS は、直近のフレームの時間（倍率を掛けない Δ 時間。Time が 0.1 秒で止めるので、10 より下は 10 と出る）の平均から出す
        const double averageSeconds = m_frameSeconds.GetAverage();
        const double framesPerSecond = averageSeconds > 0.0 ? 1.0 / averageSeconds : 0.0;
        // CPU と GPU の Frame（描画の時間の、フレーム全体の区切り。平均は直近の窓。GPU は数フレーム前の値。まだ無ければ 0）
        double cpuMilliseconds = 0.0;
        double gpuMilliseconds = 0.0;
        for (const FrameTimingSection& section : m_renderSystem->GetFrameTimings().GetSections()) {
            if (section.m_wideName == GraphicsDevice::kFrameTimingName) {
                cpuMilliseconds = section.m_cpu.GetAverage();
                gpuMilliseconds = section.m_gpu.GetAverage();
                break;
            }
        }
        // 描く要求の数（RenderQueue の列の数。本当の描く命令の数ではない）
        const std::size_t opaqueCount = queue.GetOpaqueItems().size();
        const std::size_t transparentCount = queue.GetTransparentItems().size();
        const std::size_t particleCount = queue.GetParticleItems().size();
        const std::size_t spriteCount = queue.GetSpriteItems().size();
        std::string text = language == DebugLanguage::Japanese
            ? std::format("FPS {:.1f}（{:.2f} ms）\nFrame: CPU {:.2f} ms / GPU {:.2f} ms\n描く要求: 不透明 {} / 透明 {} / 粒 {} / 2D {}", framesPerSecond, averageSeconds * 1000.0,
                  cpuMilliseconds, gpuMilliseconds, opaqueCount, transparentCount, particleCount, spriteCount)
            : std::format("FPS {:.1f} ({:.2f} ms)\nFrame: CPU {:.2f} ms / GPU {:.2f} ms\nDraw requests: opaque {} / transparent {} / particles {} / 2D {}", framesPerSecond,
                  averageSeconds * 1000.0, cpuMilliseconds, gpuMilliseconds, opaqueCount, transparentCount, particleCount, spriteCount);
        // LOD の段ごとの描く要求の数（「LOD の段」の色分けの番号を持つ要求。LodGroup の物の、選ばれた段の要求。段を使う物が無ければ出さない。DOD-2a の ③）
        std::array<std::size_t, kMaxLodLevels> lodCounts{};
        std::size_t lastLodLevel = 0;
        bool hasLodItems = false;
        for (const std::span<const RenderItem> items : { queue.GetOpaqueItems(), queue.GetTransparentItems() }) {
            for (const RenderItem& item : items) {
                const std::uint32_t level = (item.m_debugColorKeys >> (kLodDebugColorKeySlot * 8u)) & 0xFFu;
                if (level < lodCounts.size()) {
                    ++lodCounts[level];
                    lastLodLevel = std::max<std::size_t>(lastLodLevel, level);
                    hasLodItems = true;
                }
            }
        }
        if (hasLodItems) {
            text += SelectDebugText(language, "\nLOD の段（描く要求）:", "\nLOD levels (draw requests):");
            for (std::size_t level = 0; level <= lastLodLevel; ++level) {
                text += std::format(" {}: {}", level, lodCounts[level]);
            }
        }
        // 絵の左上に、半透明の黒の地と白い字を描く（窓の描く列。絵より後に積むので、絵の上に出る）
        const ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
        const ImVec2 boxMin(m_imageOrigin.x + kStatsMargin, m_imageOrigin.y + kStatsMargin);
        const ImVec2 boxMax(boxMin.x + textSize.x + kStatsPadding * 2.0f, boxMin.y + textSize.y + kStatsPadding * 2.0f);
        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(boxMin, boxMax, kStatsBackgroundColor, kStatsRounding);
        drawList->AddText(ImVec2(boxMin.x + kStatsPadding, boxMin.y + kStatsPadding), kStatsTextColor, text.c_str());
        return boxMax.y;
    }

    void GameViewPanel::ShowOverlayText(const std::string& text, float top) const {
        // Stats と同じ地と字。幅は絵の幅から隙間を引いた所で折り返す
        const float wrapWidth = std::max(1.0f, m_imageSize.x - kStatsMargin * 2.0f - kStatsPadding * 2.0f);
        const ImVec2 textSize = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrapWidth);
        const ImVec2 boxMin(m_imageOrigin.x + kStatsMargin, top + kStatsMargin);
        const ImVec2 boxMax(boxMin.x + textSize.x + kStatsPadding * 2.0f, boxMin.y + textSize.y + kStatsPadding * 2.0f);
        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(boxMin, boxMax, kStatsBackgroundColor, kStatsRounding);
        drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(boxMin.x + kStatsPadding, boxMin.y + kStatsPadding), kStatsTextColor, text.c_str(), nullptr, wrapWidth);
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
