#include "Engine/DebugTools/RenderTargetDebugPanel.h"

#if ENGINE_DEBUG_TOOLS
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

#include "ThirdParty/imgui/imgui.h"

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/DebugTargetView.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    namespace {
        /// @brief 窓の ID（### の後ろ。FW12-DBG-002）。既定の配置の登録にも使う。
        constexpr const char* kWindowId = "Render targets";
        /// @brief 一覧の幅（画素）。
        constexpr float kListWidth = 190.0f;
        /// @brief 表示の露出と深度の表示の距離の欄の範囲と速さ。
        constexpr float kExposureDragSpeed = 0.05f;
        constexpr float kMaxExposure = 64.0f;
        constexpr float kDepthRangeDragSpeed = 0.5f;
        constexpr float kMinDepthRange = 0.1f;
        constexpr float kMaxDepthRange = 2000.0f;

        /// @brief 表示の方式の名前（DebugTargetViewMode の並び）。
        [[nodiscard]] const char* GetModeLabel(DebugTargetViewMode mode, DebugLanguage language) {
            switch (mode) {
            case DebugTargetViewMode::LinearColor:
                return SelectDebugText(language, "線形の色", "Linear color");
            case DebugTargetViewMode::DisplayColor:
                return SelectDebugText(language, "見た目の色", "Display color");
            case DebugTargetViewMode::Depth:
                return SelectDebugText(language, "深度", "Depth");
            case DebugTargetViewMode::SingleChannel:
                return SelectDebugText(language, "1 つの値（R）", "Single channel (R)");
            case DebugTargetViewMode::MotionVector:
                return SelectDebugText(language, "動きの向き（RG）", "Motion (RG)");
            }
            return "?";
        }

        /// @brief キューブの面の絵の向き（kDebugTargetCubeFaceNames の並び。EnvironmentBuild.hlsli の GetCubeMapDirection から出した、キューブの中心から面の向きを
        ///        見た絵（左手系）の右と上のワールドの向き。窓が「面」の欄の下に出す。地の文なので ### を付けない。字は ASCII の -。9e1c の c②）。
        struct CubeFaceAxisText final {
            const char* m_japanese;
            const char* m_english;
        };
        constexpr std::array<CubeFaceAxisText, kDebugTargetCubeFaceCount> kCubeFaceAxisTexts = { {
            { "絵の右が -Z、上が +Y", "Image right: -Z, up: +Y" }, // +X
            { "絵の右が +Z、上が +Y", "Image right: +Z, up: +Y" }, // -X
            { "絵の右が +X、上が -Z", "Image right: +X, up: -Z" }, // +Y
            { "絵の右が +X、上が +Z", "Image right: +X, up: +Z" }, // -Y
            { "絵の右が +X、上が +Y", "Image right: +X, up: +Y" }, // +Z
            { "絵の右が -X、上が +Y", "Image right: -X, up: +Y" }, // -Z
        } };
    } // namespace

    RenderTargetDebugPanel::RenderTargetDebugPanel(DebugImGuiSystem& imGuiSystem, RenderSystem& renderSystem) : m_imGuiSystem(&imGuiSystem), m_renderSystem(&renderSystem) {
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::SceneTools);
    }

    void RenderTargetDebugPanel::Show() {
        const std::span<const DebugTargetEntry> entries = m_renderSystem->GetDebugTargets();
        if (m_selectedIndex >= static_cast<int>(entries.size())) {
            m_selectedIndex = -1;
        }
        // 閉じている間は、パスに何も写させない
        DebugTargetViewRequest request;
        if (!m_isEnabled) {
            m_renderSystem->SetDebugTargetViewRequest(request);
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        bool isOpen = true;
        if (ImGui::Begin(SelectDebugText(language, "途中の的###Render targets", "Render targets"), &isOpen)) {
            // 左: 的の一覧
            if (ImGui::BeginChild("##TargetList", ImVec2(kListWidth, 0.0f), ImGuiChildFlags_Borders)) {
                for (std::size_t index = 0; index < entries.size(); ++index) {
                    ImGui::PushID(static_cast<int>(index));
                    if (ImGui::Selectable(entries[index].m_name.c_str(), m_selectedIndex == static_cast<int>(index))) {
                        m_selectedIndex = static_cast<int>(index);
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
            ImGui::SameLine();
            // 右: 欄と絵
            if (ImGui::BeginChild("##TargetView", ImVec2(0.0f, 0.0f))) {
                if (m_selectedIndex < 0) {
                    ImGui::TextUnformatted(SelectDebugText(language, "左の一覧から的を選ぶ", "Select a target from the list"));
                }
                else {
                    const DebugTargetEntry& entry = entries[static_cast<std::size_t>(m_selectedIndex)];
                    ImGui::Text("%s  (%s)", entry.m_name.c_str(), GetModeLabel(entry.m_mode, language));
                    if (entry.m_mode == DebugTargetViewMode::LinearColor) {
                        ImGui::DragFloat(SelectDebugText(language, "表示の露出###Display exposure", "Display exposure"), &m_exposure, kExposureDragSpeed, 0.0f, kMaxExposure, "%.2f");
                    }
                    else if (entry.m_mode == DebugTargetViewMode::Depth) {
                        ImGui::DragFloat(SelectDebugText(language, "表示の距離 (m)###Depth range (m)", "Depth range (m)"), &m_depthRange, kDepthRangeDragSpeed, kMinDepthRange, kMaxDepthRange, "%.1f");
                    }
                    // 行の動かない値（形、ミップの数、露出の倍率）だけで欄を組み、m_find は呼ばない（9e1c の c②）。面とミップは行を替えても覚え、ここと、パスと PS で、行と SRV の数に収める
                    if (entry.m_mode == DebugTargetViewMode::LinearColor && entry.m_exposureScale != 1.0f) {
                        ImGui::Text("%s %.3f", SelectDebugText(language, "この的は表示の露出に次の倍率を掛ける:", "This target scales the display exposure by"), entry.m_exposureScale);
                    }
                    if (entry.m_shape == DebugTargetShape::CubeFaces) {
                        m_cubeFace = std::clamp(m_cubeFace, 0, static_cast<int>(kDebugTargetCubeFaceCount) - 1);
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextUnformatted(SelectDebugText(language, "面", "Face"));
                        for (int face = 0; face < static_cast<int>(kDebugTargetCubeFaceCount); ++face) {
                            ImGui::SameLine();
                            ImGui::RadioButton(kDebugTargetCubeFaceNames[static_cast<std::size_t>(face)], &m_cubeFace, face);
                        }
                        const CubeFaceAxisText& axis = kCubeFaceAxisTexts[static_cast<std::size_t>(m_cubeFace)];
                        ImGui::TextUnformatted(SelectDebugText(language, axis.m_japanese, axis.m_english));
                    }
                    if (entry.m_mipCount > 1u) {
                        const int maxMipLevel = static_cast<int>(entry.m_mipCount) - 1;
                        // 覚えた値は削らず、欄に出す写しだけを行のミップの数に収める（範囲の外の値は、パスと PS も収める）
                        int shownMipLevel = std::clamp(m_mipLevel, 0, maxMipLevel);
                        if (ImGui::SliderInt(SelectDebugText(language, "ミップ###Mip", "Mip"), &shownMipLevel, 0, maxMipLevel, "%d", ImGuiSliderFlags_AlwaysClamp)) {
                            m_mipLevel = shownMipLevel;
                        }
                    }
                    const RenderTarget* image = m_renderSystem->FindDebugTargetViewImage();
                    if (image == nullptr) {
                        // 読めない的（作っていない、多重サンプルで解決していない）か、このフレームに Game の視点を描いていない（Game の窓が見えない。8c-2）
                        ImGui::TextWrapped("%s", SelectDebugText(language, "このフレームは写していない（的が無いか（環境の光の行は、環境の光を一度作るまで無い）、Game の視点を描いていない）", "Not copied this frame (the target is not available (the environment lighting rows need the environment lighting to be built once), or the Game view is not drawn)."));
                    }
                    else {
                        const RenderTargetDesc& desc = image->GetDesc();
                        const ImVec2 available = ImGui::GetContentRegionAvail();
                        const float scale = std::min(available.x / static_cast<float>(desc.m_width), available.y / static_cast<float>(desc.m_height));
                        if (scale > 0.0f) {
                            ImGui::Image(ImTextureRef(static_cast<ImTextureID>(image->GetDisplaySrvGpuPointer())),
                                ImVec2(static_cast<float>(desc.m_width) * scale, static_cast<float>(desc.m_height) * scale));
                        }
                    }
                }
            }
            ImGui::EndChild();
        }
        ImGui::End();
        if (!isOpen) {
            m_isEnabled = false;
        }
        request.m_index = m_isEnabled ? m_selectedIndex : -1;
        request.m_exposure = m_exposure;
        request.m_depthRange = m_depthRange;
        request.m_cubeFace = m_cubeFace;
        request.m_mipLevel = m_mipLevel;
        m_renderSystem->SetDebugTargetViewRequest(request);
    }
} // namespace Engine
#endif
