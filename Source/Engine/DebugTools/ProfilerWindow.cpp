#include "Engine/DebugTools/ProfilerWindow.h"

#if ENGINE_DEBUG_TOOLS

#include <iterator>
#include <string>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Platform/Input.h"
#include "Engine/Render/FrameTimings.h"
#include "Engine/Render/FrustumCulling.h"
#include "Engine/Render/MeshletCullDebug.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/DebugLanguage.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        /// @brief 描画の時間の表の、1 つの値（CPU か GPU）の 2 つの枡（平均と最大。ms）を出す。値が無ければ「-」。
        void ShowTimingCells(const RollingTimingStat& stat) {
            ImGui::TableNextColumn();
            if (!stat.HasValue()) {
                ImGui::TextUnformatted("-");
                ImGui::TableNextColumn();
                ImGui::TextUnformatted("-");
                return;
            }
            ImGui::Text("%.2f", stat.GetAverage());
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", stat.GetMax());
        }

        /// @brief メッシュシェーダーの道の塊の数（GPU の数え札。メインの視点の 1 フレームの平均）と、カリングの視点を止める印・試しごとの切りの印（DOD-2 の ⑫b）。
        void ShowMeshletCullStats(MeshletCullDebug& debug, DebugLanguage language) {
            bool isFrozen = debug.IsViewFrozen();
            if (ImGui::Checkbox(SelectDebugText(language, "カリングの視点を止める###Freeze culling view", "Freeze culling view"), &isFrozen)) {
                debug.SetViewFrozen(isFrozen);
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                ImGui::SetTooltip("%s", SelectDebugText(language,
                                             "メインの視点の、CPU の視錐台とメッシュシェーダーの道の視錐台・錐の試しを、止めた時の視点で行う（カメラを外へ動かすと、捨てた物と塊が消えているのが見える）。"
                                             "止めている間、メッシュシェーダーの道の遮蔽は試さない。LOD の選びは止めない",
                                             "Run the main view's CPU frustum test and the mesh shader path's frustum and cone tests with the view at the moment of freezing "
                                             "(move the camera out to see the culled objects and meshlets missing). Occlusion is not tested on the mesh shader path while frozen; "
                                             "LOD selection is not frozen"));
            }
            bool isLodFrozen = debug.IsLodViewFrozen();
            ImGui::SameLine();
            if (ImGui::Checkbox(SelectDebugText(language, "LOD の視点を止める###Freeze LOD view", "Freeze LOD view"), &isLodFrozen)) {
                debug.SetLodViewFrozen(isLodFrozen);
            }
            bool isFrustumTestEnabled = debug.IsFrustumTestEnabled();
            if (ImGui::Checkbox(SelectDebugText(language, "塊の視錐台###Meshlet frustum test", "Meshlet frustum"), &isFrustumTestEnabled)) {
                debug.SetFrustumTestEnabled(isFrustumTestEnabled);
            }
            bool isConeTestEnabled = debug.IsConeTestEnabled();
            ImGui::SameLine();
            if (ImGui::Checkbox(SelectDebugText(language, "塊の錐###Meshlet cone test", "Meshlet cone"), &isConeTestEnabled)) {
                debug.SetConeTestEnabled(isConeTestEnabled);
            }
            bool isSpheresShown = debug.IsSelectedMeshletSpheresShown();
            ImGui::SameLine();
            if (ImGui::Checkbox(SelectDebugText(language, "選んだ物の塊の球###Selected meshlet spheres", "Selected meshlet spheres"), &isSpheresShown)) {
                debug.SetSelectedMeshletSpheresShown(isSpheresShown);
            }
            const MeshletCullStats& stats = debug.GetStats();
            if (!stats.m_isValid) {
                ImGui::TextDisabled("%s", SelectDebugText(language, "GPU の塊: まだ数が無い（メッシュシェーダーの道で描くと出る）", "GPU meshlets: no counts yet (shown when drawing on the mesh shader path)"));
                return;
            }
            const auto& early = stats.m_slots[static_cast<std::size_t>(MeshletCullSlot::OpaqueEarly)];
            const auto& late = stats.m_slots[static_cast<std::size_t>(MeshletCullSlot::OpaqueLate)];
            const auto& shadow = stats.m_slots[static_cast<std::size_t>(MeshletCullSlot::Shadow)];
            ImGui::TextDisabled(SelectDebugText(language, "GPU の塊 1 段目: 試した %u、描いた %u、視錐台 %u、錐 %u、遮蔽 %u（1 フレームの平均。数十フレーム前）",
                                    "GPU meshlets, phase 1: tested %u, drawn %u, frustum %u, cone %u, occluded %u (per-frame average, tens of frames ago)"),
                early.m_tested, early.m_drawn, early.m_frustum, early.m_cone, early.m_occluded);
            ImGui::TextDisabled(SelectDebugText(language, "GPU の塊 2 段目: 描いた %u、遮蔽 %u、1 段目で描いた %u。影: 試した %u、描いた %u",
                                    "GPU meshlets, phase 2: drawn %u, occluded %u, drawn in phase 1 %u; shadows: tested %u, drawn %u"),
                late.m_drawn, late.m_occluded, late.m_drawnEarlier, shadow.m_tested, shadow.m_drawn);
        }
    } // namespace

    ProfilerWindow::ProfilerWindow(DebugImGuiSystem& imGuiSystem, const Input& input, RenderSystem& renderSystem)
        : m_imGuiSystem(&imGuiSystem), m_input(&input), m_renderSystem(&renderSystem) {
        // 既定の配置では見る物のタブ（ログと同じ節）
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::Bottom);
    }

    void ProfilerWindow::SetEnabled(bool isEnabled) {
        m_isFocusRequested = isEnabled && !m_isEnabled;
        m_isEnabled = isEnabled;
    }

    void ProfilerWindow::Show() {
        if (!m_isEnabled) {
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        if (m_isFocusRequested) {
            ImGui::SetNextWindowFocus();
            m_isFocusRequested = false;
        }
        const std::string title = std::string(SelectDebugText(language, "プロファイラー", "Profiler")) + "###" + kWindowId;
        if (!ImGui::Begin(title.c_str(), &m_isEnabled)) {
            ImGui::End();
            return;
        }
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::Text("FPS: %.1f (%.2f ms)", io.Framerate, io.Framerate > 0.0f ? 1000.0f / io.Framerate : 0.0f);
        ImGui::Text("%s: %s", SelectDebugText(language, "ImGui がキーボードを使用中", "Keyboard captured"),
            m_input->IsCaptured() ? SelectDebugText(language, "はい", "yes") : SelectDebugText(language, "いいえ", "no"));
        ImGui::Separator();
        RenderSystem& renderSystem = *m_renderSystem;
        // 切り替え（比べと壊して確かめる用。計算のキューは、レイの影か遮蔽が on のフレームにだけ効く。RayQuery の無い GPU では効かない）
        bool isAsyncComputeEnabled = renderSystem.IsAsyncComputeEnabled();
        if (ImGui::Checkbox(SelectDebugText(language, "計算のキューを使う（レイの影と遮蔽の加速構造）###Use async compute (acceleration structures)", "Use async compute (acceleration structures)"),
                &isAsyncComputeEnabled)) {
            renderSystem.SetAsyncComputeEnabled(isAsyncComputeEnabled);
        }
        bool isParallelRecordingEnabled = renderSystem.IsParallelRecordingEnabled();
        if (ImGui::Checkbox(SelectDebugText(language, "並べて記録する（影の束をワーカーで）###Parallel recording (shadow batch on a worker)", "Parallel recording (shadow batch on a worker)"),
                &isParallelRecordingEnabled)) {
            renderSystem.SetParallelRecordingEnabled(isParallelRecordingEnabled);
        }
        // 視錐台のカリング（DOD-2a の ①。切ると、どの要求も、どの視点と影の段でも描く）と、メインの視点の前のフレームの数
        bool isFrustumCullingEnabled = renderSystem.IsFrustumCullingEnabled();
        if (ImGui::Checkbox(SelectDebugText(language, "視錐台のカリング（見えない物を描かない）###Frustum culling (skip objects outside the view)", "Frustum culling (skip objects outside the view)"),
                &isFrustumCullingEnabled)) {
            renderSystem.SetFrustumCullingEnabled(isFrustumCullingEnabled);
        }
        // 遮蔽のカリング（DOD-2 の ⑦。切ると、深度の山を作らず、草木を遮蔽で外さない。前後の比べ用）
        bool isOcclusionCullingEnabled = renderSystem.IsOcclusionCullingEnabled();
        if (ImGui::Checkbox(SelectDebugText(language, "遮蔽のカリング（隠れた草木を描かない）###Occlusion culling (skip hidden vegetation)", "Occlusion culling (skip hidden vegetation)"),
                &isOcclusionCullingEnabled)) {
            renderSystem.SetOcclusionCullingEnabled(isOcclusionCullingEnabled);
        }
        // メッシュシェーダーの道（DOD-2 の ⑩。auto は今は off と同じ。メッシュシェーダーの無い GPU ではどれでも頂点シェーダーの道。settings.json の graphics.meshShaderPath に残る）
        int meshShaderPath = static_cast<int>(renderSystem.GetMeshShaderPathMode());
        const char* const meshShaderPathNames[] = { "auto", "on", "off" };
        if (ImGui::Combo(SelectDebugText(language, "メッシュシェーダーの道（塊を選んで描く）###Mesh shader path (cull meshlets)", "Mesh shader path (cull meshlets)"), &meshShaderPath, meshShaderPathNames,
                static_cast<int>(std::size(meshShaderPathNames)))) {
            renderSystem.SetMeshShaderPathMode(static_cast<MeshShaderPathMode>(meshShaderPath));
        }
        const OcclusionStats& occlusion = renderSystem.GetOcclusionStats();
        ImGui::TextDisabled(SelectDebugText(language, "遮蔽の候補 %u、1 段目 %u、2 段目 %u、遮蔽で外した %u（メインの視点。数フレーム前）",
                                "occlusion candidates %u, phase 1 %u, phase 2 %u, occluded %u (main view, a few frames ago)"),
            static_cast<unsigned int>(occlusion.m_candidateCount), static_cast<unsigned int>(occlusion.m_phase1Count), static_cast<unsigned int>(occlusion.m_phase2Count),
            static_cast<unsigned int>(occlusion.m_occludedCount));
        const FrustumCullingStats& culling = renderSystem.GetFrustumCullingStats();
        ImGui::TextDisabled(SelectDebugText(language, "CPU の視錐台: 物 %u、見える %u、影の段に入る %u（メインの視点）", "CPU frustum: objects %u, visible %u, shadow casters %u (main view)"),
            static_cast<unsigned int>(culling.m_objectCount), static_cast<unsigned int>(culling.m_visibleCount), static_cast<unsigned int>(culling.m_shadowCasterCount));
        ShowMeshletCullStats(renderSystem.GetMeshletCullDebug(), language);
        const FrameTimings& timings = renderSystem.GetFrameTimings();
        ImGui::TextDisabled(SelectDebugText(language, "ms。平均と最大は直近 %u フレーム。CPU はこのフレーム、GPU は %u フレーム前の値",
                                "ms; average and max over the last %u frames; CPU is this frame, GPU is %u frames ago"),
            static_cast<unsigned int>(RollingTimingStat::kWindowSize), static_cast<unsigned int>(GraphicsDevice::kFrameCount));
        constexpr ImGuiTableFlags kTableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit;
        if (ImGui::BeginTable("##FrameTimings", 5, kTableFlags)) {
            ImGui::TableSetupColumn(SelectDebugText(language, "区切り###Section", "Section"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(SelectDebugText(language, "CPU 平均###CPU avg", "CPU avg"));
            ImGui::TableSetupColumn(SelectDebugText(language, "CPU 最大###CPU max", "CPU max"));
            ImGui::TableSetupColumn(SelectDebugText(language, "GPU 平均###GPU avg", "GPU avg"));
            ImGui::TableSetupColumn(SelectDebugText(language, "GPU 最大###GPU max", "GPU max"));
            ImGui::TableHeadersRow();
            for (const FrameTimingSection& section : timings.GetSections()) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(section.m_name.c_str());
                ShowTimingCells(section.m_cpu);
                ShowTimingCells(section.m_gpu);
            }
            ImGui::EndTable();
        }
        ImGui::End();
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
