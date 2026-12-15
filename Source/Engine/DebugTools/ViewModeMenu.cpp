#include "Engine/DebugTools/ViewModeMenu.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "Engine/Render/PathTracePass.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        /// @brief 材質と光の表示の名前（日本語と英語。MaterialDebugView の番号の順。色分けの枠は GetMaterialDebugViewLabel が枠の名前から作る）。
        struct ViewLabel final {
            const char* m_japanese;
            const char* m_english;
        };
        constexpr std::array<ViewLabel, static_cast<std::size_t>(MaterialDebugView::DebugColorKey0)> kViewLabels = { {
            { "通常", "Shaded" },
            { "法線", "Normal" },
            { "頂点の法線", "Vertex normal" },
            { "基本色", "Base color" },
            { "粗さ", "Roughness" },
            { "金属", "Metallic" },
            { "遮蔽（材質）", "Occlusion (material)" },
            { "発光", "Emissive" },
            { "光だけ", "Lighting only" },
            { "影だけ", "Shadow" },
            { "位置", "World position" },
            { "影の段の色分け", "Shadow cascades" },
        } };

        /// @brief 一覧の見出しと、その下に並べる表示（並びは一覧の順）。
        struct ViewGroup final {
            const char* m_japanese;
            const char* m_english;
            std::span<const MaterialDebugView> m_views;
        };
        constexpr std::array kMaterialViews = { MaterialDebugView::BaseColor, MaterialDebugView::Normal, MaterialDebugView::VertexNormal, MaterialDebugView::Roughness,
            MaterialDebugView::Metallic, MaterialDebugView::Occlusion, MaterialDebugView::Emissive, MaterialDebugView::Wetness };
        constexpr std::array kLightViews = { MaterialDebugView::LightingOnly, MaterialDebugView::Shadow, MaterialDebugView::ShadowCascades, MaterialDebugView::PunctualLightCount };
        constexpr std::array kShapeViews = { MaterialDebugView::WorldPosition, MaterialDebugView::Meshlet };

        /// @brief 通常でないときの、一覧の字の色（黄色）。
        constexpr ImVec4 kActiveTextColor(1.0f, 0.85f, 0.3f, 1.0f);

        /// @brief 一覧の幅の字の数の目安（字の大きさの倍数。「影の段の色分け」と途中の的の名前が入る幅）。
        constexpr float kMenuWidthInFontSizes = 11.0f;
    } // namespace

    std::string GetMaterialDebugViewLabel(MaterialDebugView view, std::span<const RenderSystem::DebugColorKeyName> colorKeys, DebugLanguage language) {
        const auto index = static_cast<std::size_t>(view);
        if (index < kViewLabels.size()) {
            return SelectDebugText(language, kViewLabels[index].m_japanese, kViewLabels[index].m_english);
        }
        if (view == MaterialDebugView::PunctualLightCount) {
            return SelectDebugText(language, "光の数", "Light count");
        }
        if (view == MaterialDebugView::Wetness) {
            return SelectDebugText(language, "濡れ", "Wetness");
        }
        if (view == MaterialDebugView::Meshlet) {
            return SelectDebugText(language, "塊（メッシュレット）", "Meshlets");
        }
        if (view >= MaterialDebugView::DebugColorKey0 && view < MaterialDebugView::PunctualLightCount) {
            const std::size_t slot = index - static_cast<std::size_t>(MaterialDebugView::DebugColorKey0);
            if (slot < colorKeys.size()) {
                return std::format("{}{}", SelectDebugText(language, "色分け: ", "Color by: "),
                    language == DebugLanguage::Japanese ? colorKeys[slot].m_japanese : colorKeys[slot].m_english);
            }
            return std::format("{}{}", SelectDebugText(language, "色分け ", "Color key "), slot);
        }
        return "?";
    }

    std::string GetViewModeLabel(const ViewModeSelection& selection, std::span<const RenderSystem::DebugColorKeyName> colorKeys, std::span<const DebugTargetEntry> debugTargets,
        DebugLanguage language) {
        if (selection.m_isPathTraced) {
            return SelectDebugText(language, "パストレース（参照）", "Path traced (reference)");
        }
        if (selection.m_debugTargetIndex >= 0) {
            const auto index = static_cast<std::size_t>(selection.m_debugTargetIndex);
            const std::string_view name = index < debugTargets.size() ? std::string_view(debugTargets[index].m_name) : std::string_view("?");
            return std::format("{}{}", SelectDebugText(language, "途中の的: ", "Target: "), name);
        }
        return GetMaterialDebugViewLabel(selection.m_materialView, colorKeys, language);
    }

    std::optional<ViewModeSelection> ShowViewModeMenu(const char* id, const ViewModeSelection& selection, std::span<const RenderSystem::DebugColorKeyName> colorKeys,
        std::span<const DebugTargetEntry> debugTargets, bool isPathTraceAvailable, DebugLanguage language) {
        std::optional<ViewModeSelection> result;
        const std::string preview = GetViewModeLabel(selection, colorKeys, debugTargets, language);
        ImGui::PushID(id);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * kMenuWidthInFontSizes);
        const bool isUsual = selection.IsUsual();
        if (!isUsual) {
            ImGui::PushStyleColor(ImGuiCol_Text, kActiveTextColor);
        }
        const bool isOpen = ImGui::BeginCombo(SelectDebugText(language, "表示###ViewMode", "View###ViewMode"), preview.c_str(), ImGuiComboFlags_HeightLarge);
        if (!isUsual) {
            ImGui::PopStyleColor();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            ImGui::SetTooltip("%s", SelectDebugText(language,
                                         "この窓の絵の表示（ほかの窓とは別）。材質の値と影・位置・光の数は、光とポストエフェクトの代わりに値を色で出す。光だけ・段の色分け・色分けは、いつもの光のまま色を変える",
                                         "What this view shows (separate from the other view). Material values, shadow, position and light count replace lighting and post effects; "
                                         "lighting only, cascades and color keys keep the usual lighting"));
        }
        if (isOpen) {
            // 材質と光の表示の行（選ぶと途中の的を外す）
            const auto showView = [&](MaterialDebugView view) {
                const std::string label = GetMaterialDebugViewLabel(view, colorKeys, language);
                const bool isSelected = selection.m_debugTargetIndex < 0 && !selection.m_isPathTraced && selection.m_materialView == view;
                ImGui::PushID(static_cast<int>(view));
                if (ImGui::Selectable(label.c_str(), isSelected) && !isSelected) {
                    result = ViewModeSelection{ view, -1 };
                }
                ImGui::PopID();
            };
            showView(MaterialDebugView::None);
            // 描き方（PT0）。パストレースを選ぶと、材質の表示と途中の的は通常に戻る（ほかを選ぶと、パストレースは外れる）
            if (isPathTraceAvailable) {
                ImGui::SeparatorText(SelectDebugText(language, "描き方", "Rendering"));
                const bool isSelected = selection.m_isPathTraced;
                if (ImGui::Selectable(SelectDebugText(language, "パストレース（参照）###PathTrace", "Path traced (reference)###PathTrace"), isSelected) && !isSelected) {
                    result = ViewModeSelection{ MaterialDebugView::None, -1, true };
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                    ImGui::SetTooltip("%s", SelectDebugText(language,
                                                 "止まっている間に 1 画素ずつ蓄積して収束させる参照の絵（重い。1 度に 1 つの窓だけ。粒・トゥーンの輪郭線・格子は出ない。選んだ物の縁とデバッグの線は、物を透かして出る）",
                                                 "A reference image that converges while the view stays still (heavy; one view at a time; no particles, toon outlines or grid; the selection outline and debug lines show through objects)"));
                }
            }
            const std::array<ViewGroup, 3> groups = { {
                { "材質", "Material", kMaterialViews },
                { "光", "Lighting", kLightViews },
                { "形", "Shape", kShapeViews },
            } };
            for (const ViewGroup& group : groups) {
                ImGui::SeparatorText(SelectDebugText(language, group.m_japanese, group.m_english));
                for (const MaterialDebugView view : group.m_views) {
                    showView(view);
                }
            }
            if (!colorKeys.empty()) {
                ImGui::SeparatorText(SelectDebugText(language, "色分け", "Color keys"));
                const std::size_t count = std::min<std::size_t>(colorKeys.size(), kDebugColorKeyCount);
                for (std::size_t slot = 0; slot < count; ++slot) {
                    showView(GetDebugColorKeyView(static_cast<std::uint32_t>(slot)));
                }
            }
            if (!debugTargets.empty()) {
                ImGui::SeparatorText(SelectDebugText(language, "途中の的", "Render targets"));
                for (std::size_t i = 0; i < debugTargets.size(); ++i) {
                    const bool isSelected = !selection.m_isPathTraced && selection.m_debugTargetIndex == static_cast<int>(i);
                    ImGui::PushID(static_cast<int>(1000 + i));
                    if (ImGui::Selectable(debugTargets[i].m_name.c_str(), isSelected) && !isSelected) {
                        result = ViewModeSelection{ MaterialDebugView::None, static_cast<int>(i) };
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
        return result;
    }

    void ShowPathTraceStatus(PathTracePass& pass, DebugLanguage language) {
        ImGui::PushID("PathTraceStatus");
        ImGui::SameLine();
        const std::uint32_t sampleCount = pass.GetSampleCount();
        const std::uint32_t targetCount = pass.GetTargetSampleCount();
        const bool isDone = sampleCount >= targetCount;
        if (isDone) {
            ImGui::PushStyleColor(ImGuiCol_Text, kActiveTextColor);
        }
        ImGui::Text("%u / %u spp  %.1f s", sampleCount, targetCount, pass.GetElapsedSeconds());
        if (isDone) {
            ImGui::PopStyleColor();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            ImGui::SetTooltip("%s", SelectDebugText(language, "蓄積したサンプルの数 / 目標と、やり直してからの秒（目標に届いたら止まる。黄色は届いた）",
                                         "Accumulated samples / target and seconds since the reset (stops at the target; yellow when reached)"));
        }
        ImGui::SameLine();
        int target = static_cast<int>(targetCount);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.0f);
        if (ImGui::InputInt(SelectDebugText(language, "目標###Target", "Target"), &target, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue)) {
            pass.SetTargetSampleCount(static_cast<std::uint32_t>(std::max(target, 1)));
        }
        // 反射の上限（PT3。計画の問 T26。変えたらやり直す）
        ImGui::SameLine();
        int bounces = static_cast<int>(pass.GetMaxBounceCount());
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 3.0f);
        if (ImGui::InputInt(SelectDebugText(language, "反射の上限###Max bounces", "Max bounces"), &bounces, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue)) {
            pass.SetMaxBounceCount(static_cast<std::uint32_t>(std::max(bounces, 1)));
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            ImGui::SetTooltip("%s", SelectDebugText(language, "絵の経路が向きを引く回数の上限（1〜64。既定 8）。3 回目からは、経路の重みに応じて確率で打ち切る",
                                         "How many times a path in the Image output may bounce (1-64, default 8). From the third bounce, paths end at random by their weight"));
        }
        // 環境の引き方（PT4。計画の問 T32。変えたらやり直す。3 つとも期待値は同じで、ノイズだけが違う）
        static constexpr std::array<std::pair<const char*, const char*>, static_cast<std::size_t>(PathTraceEnvironmentSampling::Count)> kEnvironmentLabels = { {
            { "MIS", "MIS" },
            { "次イベント推定だけ", "Next event only" },
            { "BSDF だけ", "BSDF only" },
        } };
        ImGui::SameLine();
        const auto environmentIndex = static_cast<std::size_t>(pass.GetEnvironmentSampling());
        const auto& environmentLabel = kEnvironmentLabels[environmentIndex];
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
        if (ImGui::BeginCombo(SelectDebugText(language, "環境の引き方###Environment sampling", "Environment sampling"),
                SelectDebugText(language, environmentLabel.first, environmentLabel.second))) {
            for (std::size_t index = 0; index < kEnvironmentLabels.size(); ++index) {
                const bool isSelected = index == environmentIndex;
                // 日本語は "<日本語>###<英語>"（FW12-DBG-002）。一覧の字（preview）には ### を付けない
                const std::string itemLabel = language == DebugLanguage::Japanese ? std::format("{}###{}", kEnvironmentLabels[index].first, kEnvironmentLabels[index].second)
                                                                                   : std::string(kEnvironmentLabels[index].second);
                if (ImGui::Selectable(itemLabel.c_str(), isSelected) && !isSelected) {
                    pass.SetEnvironmentSampling(static_cast<PathTraceEnvironmentSampling>(index));
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            ImGui::SetTooltip("%s", SelectDebugText(language,
                                         "空から作る環境の光の数え方。MIS は 環境の明るい所へ向けた影のレイと、BSDF で引いたレイの両方を重みで混ぜる（既定）。"
                                         "ほかの 2 つは比べ用で、平均は同じになりノイズだけが違う。環境の光が off（一様な環境光）のときは、どれも BSDF のレイだけ",
                                         "How the image path counts the environment light made from the sky. MIS mixes shadow rays toward bright parts of the environment "
                                         "with rays drawn from the BSDF (default). The other two are for comparison: the average is the same and only the noise differs. "
                                         "With the environment light off (uniform ambient color), all three use BSDF rays only"));
        }
        ImGui::SameLine();
        if (ImGui::Button(SelectDebugText(language, "やり直す###Reset", "Reset"))) {
            pass.RequestReset();
        }
        // 出す物（PT1。計画の問 T10）: 絵か、1 回目の当たりの値（ラスターの材質の表示と同じ式）か、光だけ（影なし。PT2）
        static constexpr std::array<std::pair<const char*, const char*>, static_cast<std::size_t>(PathTraceOutput::Count)> kOutputLabels = { {
            { "絵", "Image" },
            { "基本色", "Base color" },
            { "法線", "Normal" },
            { "頂点の法線", "Vertex normal" },
            { "発光", "Emissive" },
            { "金属", "Metallic" },
            { "粗さ", "Roughness" },
            { "光だけ（影なし）", "Lighting only (no shadows)" },
        } };
        ImGui::SameLine();
        const auto outputIndex = static_cast<std::size_t>(pass.GetOutput());
        const auto& outputLabel = kOutputLabels[outputIndex];
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
        if (ImGui::BeginCombo(SelectDebugText(language, "出す物###Output", "Output"), SelectDebugText(language, outputLabel.first, outputLabel.second))) {
            for (std::size_t index = 0; index < kOutputLabels.size(); ++index) {
                const bool isSelected = index == outputIndex;
                // 日本語は "<日本語>###<英語>"（FW12-DBG-002）。一覧の字（preview）には ### を付けない
                const std::string itemLabel = language == DebugLanguage::Japanese ? std::format("{}###{}", kOutputLabels[index].first, kOutputLabels[index].second)
                                                                                   : std::string(kOutputLabels[index].second);
                if (ImGui::Selectable(itemLabel.c_str(), isSelected) && !isSelected) {
                    pass.SetOutput(static_cast<PathTraceOutput>(index));
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            ImGui::SetTooltip("%s", SelectDebugText(language,
                                         "蓄積する値。絵は 経路（太陽・点・スポットの直接光と影、照り返し、空と環境の光、発光）。光だけ（影なし）は 基本色を灰色にした影なしの直接光"
                                         "（ラスターの「光だけ」と比べる）。ほかは最初に当たった点の値を、材質の値の表示と同じ式で出す（ポストエフェクトを外す）",
                                         "What to accumulate. Image is the full path (direct sun, point and spot light with shadows, bounces, sky and environment light, emissive). "
                                         "Lighting only (no shadows) is unshadowed direct lighting on a gray base color (compare it with the raster Lighting only view). "
                                         "The others show the first hit's value with the same encoding as the material value views (post effects off)"));
        }
        ImGui::PopID();
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
