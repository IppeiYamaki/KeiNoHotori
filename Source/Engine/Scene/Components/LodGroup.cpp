#include "Engine/Scene/Components/LodGroup.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "Engine/Graphics/Mesh.h"
#include "Engine/Scene/Components/Animator.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/Resources/MeshLodBuilder.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/DebugCode.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/CodeLiteral.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace Engine {
    namespace {
        constexpr float kInfinity = std::numeric_limits<float>::infinity();

        /// @brief 既定の境の最後の段（これより小さい物は描かない。仮の値）。
        constexpr float kDefaultLastLodScreenHeight = 0.02f;

        /// @brief インスペクターの帯の幅の速さ（範囲はセッターと同じ 0〜1）。
        constexpr float kFadeWidthDragSpeed = 0.005f;
#if ENGINE_DEBUG_TOOLS
        constexpr float kBuildRatioDragSpeed = 0.25f;   ///< 「段を作る」の割合の欄の速さ（%）
        constexpr float kMinBuildRatioPercent = 0.1f;   ///< 「段を作る」の割合の下限（%）
        constexpr float kMaxBuildRatioPercent = 99.0f;  ///< 「段を作る」の割合の上限（%）
#endif

        /// @brief SelectLodLevel の本体（境の列を確かめない。LodGroup は、置くときに確かめた列だけを持つので、毎フレーム確かめ直さない）。
        [[nodiscard]] LodSelection SelectLodLevelUnchecked(float screenHeight, std::span<const float> screenHeights, float fadeWidth) {
            const float height = std::isnan(screenHeight) ? kInfinity : std::max(screenHeight, 0.0f);
            const bool hasBand = std::isfinite(fadeWidth) && fadeWidth > 0.0f;
            const auto levelCount = static_cast<std::uint32_t>(screenHeights.size());
            for (std::uint32_t level = 0; level < levelCount; ++level) {
                const float lower = screenHeights[level];
                if (!(height >= lower)) {
                    continue;
                }
                LodSelection selection;
                selection.m_level = level;
                // 帯は境の上 [lower, lower × (1 + 幅)) で、1 つ上の境を超えない。境が 0（消さない段）の所には作らない
                if (hasBand && lower > 0.0f) {
                    const float upper = std::min(lower * (1.0f + fadeWidth), level == 0 ? kInfinity : screenHeights[level - 1]);
                    if (height < upper && upper > lower) {
                        selection.m_fadeLevel = level + 1 < levelCount ? level + 1 : kLodCulled;
                        selection.m_fade = std::clamp((upper - height) / (upper - lower), 0.0f, 1.0f);
                    }
                }
                return selection;
            }
            // 最後の境より小さい: 描かない
            LodSelection culled;
            culled.m_level = kLodCulled;
            return culled;
        }
    } // namespace

    float ComputeLodScreenHeight(float radius, float distance, float projectionYScale) {
        if (!std::isfinite(radius) || !std::isfinite(distance) || !std::isfinite(projectionYScale) || radius < 0.0f || !(projectionYScale > 0.0f) || distance <= radius) {
            return kInfinity;
        }
        const float screenHeight = radius * projectionYScale / distance;
        return std::isfinite(screenHeight) ? screenHeight : kInfinity;
    }

    bool AreValidLodScreenHeights(std::span<const float> screenHeights) {
        if (screenHeights.empty() || screenHeights.size() > kMaxLodLevels) {
            return false;
        }
        for (std::size_t index = 0; index < screenHeights.size(); ++index) {
            const float value = screenHeights[index];
            if (!std::isfinite(value) || value < 0.0f || value > 1.0f) {
                return false;
            }
            // 0 は最後の段だけ（消さない段）。前の境より小さい（狭義の減少）
            if ((value == 0.0f && index + 1 != screenHeights.size()) || (index > 0 && !(value < screenHeights[index - 1]))) {
                return false;
            }
        }
        return true;
    }

    std::vector<float> MakeDefaultLodScreenHeights(std::size_t levelCount) {
        const std::size_t count = std::clamp<std::size_t>(levelCount, 1, kMaxLodLevels);
        std::vector<float> screenHeights(count);
        float value = 0.5f;
        for (std::size_t index = 0; index + 1 < count; ++index) {
            screenHeights[index] = value;
            value *= 0.5f;
        }
        // 最後の段は 0.02 か、1 つ上の境の半分の小さい方（段が多いとき、上の境より小さく保つ）
        screenHeights[count - 1] = count == 1 ? kDefaultLastLodScreenHeight : std::min(kDefaultLastLodScreenHeight, screenHeights[count - 2] * 0.5f);
        return screenHeights;
    }

    LodSelection SelectLodLevel(float screenHeight, std::span<const float> screenHeights, float fadeWidth) {
        if (!AreValidLodScreenHeights(screenHeights)) {
            return LodSelection{};
        }
        return SelectLodLevelUnchecked(screenHeight, screenHeights, fadeWidth);
    }

    LodGroup::LodGroup() = default;

    LodGroup::~LodGroup() = default;

    bool LodGroup::SetLevels(std::span<const std::shared_ptr<Mesh>> meshes) {
        if (meshes.empty() || meshes.size() > kMaxLodLevels) {
            ENGINE_LOG_ERROR(std::format("failed: LOD group level count {} must be 1 to {}; the levels were not changed.", meshes.size(), kMaxLodLevels));
            return false;
        }
        const std::vector<float> defaults = MakeDefaultLodScreenHeights(meshes.size());
        for (std::size_t level = 0; level < kMaxLodLevels; ++level) {
            m_meshes[level] = level < meshes.size() ? meshes[level] : nullptr;
            m_screenHeights[level] = level < defaults.size() ? defaults[level] : 0.0f;
        }
        m_levelCount = meshes.size();
        m_levelSourceMeshId = 0;
        return true;
    }

    bool LodGroup::SetLevelsFromMesh(const std::shared_ptr<Mesh>& mesh) { return SetLevelsFromMesh(mesh.get()); }

    bool LodGroup::SetLevelsFromMesh(const Mesh* mesh) {
        if (mesh == nullptr || mesh->GetLodMeshes().empty()) {
            return false;
        }
        const std::span<const std::shared_ptr<Mesh>> lodMeshes = mesh->GetLodMeshes();
        std::vector<std::shared_ptr<Mesh>> levels;
        levels.reserve(lodMeshes.size() + 1);
        levels.push_back(nullptr); // 段 0 は MeshRenderer の Mesh
        levels.insert(levels.end(), lodMeshes.begin(), lodMeshes.end());
        if (!SetLevels(levels)) {
            return false;
        }
        m_levelSourceMeshId = mesh->GetId();
        return true;
    }

    bool LodGroup::IsForMesh(const Mesh* mesh) const { return m_levelSourceMeshId == 0 || (mesh != nullptr && mesh->GetId() == m_levelSourceMeshId); }

    bool LodGroup::SetLevelScreenHeights(std::span<const float> screenHeights) {
        if (!AreValidLodScreenHeights(screenHeights)) {
            ENGINE_LOG_ERROR(std::format("failed: LOD group screen heights must be 1 to {} finite values in [0, 1], strictly decreasing (only the last may be 0); the levels were not changed.", kMaxLodLevels));
            return false;
        }
        // 段の数が減れば、後ろの段の Mesh を手放す（増えた段の Mesh は nullptr）
        for (std::size_t level = 0; level < kMaxLodLevels; ++level) {
            m_screenHeights[level] = level < screenHeights.size() ? screenHeights[level] : 0.0f;
            if (level >= screenHeights.size()) {
                m_meshes[level] = nullptr;
            }
        }
        m_levelCount = screenHeights.size();
        return true;
    }

    void LodGroup::SetLevelMesh(std::size_t level, std::shared_ptr<Mesh> mesh) {
        ENGINE_ASSERT(level < m_levelCount, "LOD group level is out of range.");
        if (level < m_levelCount) {
            m_meshes[level] = std::move(mesh);
        }
    }

    const Mesh* LodGroup::FindLevelMesh(std::size_t level) const { return level < m_levelCount ? m_meshes[level].get() : nullptr; }

    void LodGroup::SetFadeWidth(float width) {
        [[maybe_unused]] const bool isValid = std::isfinite(width) && width >= 0.0f && width <= 1.0f;
        ENGINE_ASSERT(isValid, "LOD group fade width must be finite and in [0, 1].");
        m_fadeWidth = std::isfinite(width) ? std::clamp(width, 0.0f, 1.0f) : kDefaultLodFadeWidth;
    }

    void LodGroup::UpdateSelection(const BoundingSphere& worldSphere, const Vector3& cameraPosition, float projectionYScale, float bias) {
        const float usedBias = std::isfinite(bias) && bias > 0.0f ? bias : 1.0f;
        const float distance = (worldSphere.m_center - cameraPosition).Length();
        m_screenHeight = ComputeLodScreenHeight(worldSphere.m_radius, distance, projectionYScale) * usedBias;
        m_selection = SelectLevel(m_screenHeight);
    }

    void LodGroup::ResetSelection() {
        m_screenHeight = kInfinity;
        m_selection = SelectLevel(kInfinity);
    }

    void LodGroup::UpdateSelectionForView(const LodSelectionView& view, const Mesh* rendererMesh, const Matrix& world) {
        // 段の形は同じ大きさなので、段 0 の Mesh の箱で測る。描くカメラの無いフレームと、測る Mesh の無い物は段 0
        const Mesh* boundsMesh = FindLevelMesh(0) != nullptr ? FindLevelMesh(0) : rendererMesh;
        if (!view.m_hasCamera || boundsMesh == nullptr) {
            ResetSelection();
            return;
        }
        UpdateSelection(MakeWorldBoundingSphere(boundsMesh->GetLocalBoundsMin(), boundsMesh->GetLocalBoundsMax(), world), view.m_cameraPosition, view.m_projectionYScale,
            view.m_bias);
    }

    const Mesh* LodGroup::FindDrawMesh(const Mesh* rendererMesh) const {
        if (m_levelCount == 0) {
            return rendererMesh; // 段が無い: いつも MeshRenderer の Mesh
        }
        // 替わり目の帯の中は、割合の大きい方の段（影とレイの場面の段。2 つの段を画素ごとに分けて描く並びは FindDrawLevels。DOD-2a の ④）。描かない段（kLodCulled）と、
        // 段の数以上の段は何も描かない
        const std::uint32_t level = m_selection.GetDominantLevel();
        if (level >= m_levelCount) {
            return nullptr;
        }
        if (level == 0 && m_meshes[0] == nullptr) {
            return rendererMesh;
        }
        return m_meshes[level].get(); // 段 1 から後の nullptr は、その段を描かない
    }

    std::size_t LodGroup::FindDrawLevels(const Mesh* rendererMesh, std::array<LodDrawLevel, 2>& outLevels) const {
        if (m_levelCount == 0) {
            if (rendererMesh == nullptr) {
                return 0;
            }
            outLevels[0] = LodDrawLevel{ rendererMesh, 0, 0.0f, false }; // 段が無い: いつも MeshRenderer の Mesh
            return 1;
        }
        // 段 level の Mesh（段 0 の Mesh が無ければ MeshRenderer の Mesh。描かない段と、段の数以上は nullptr）
        const auto findLevelMesh = [this, rendererMesh](std::uint32_t level) -> const Mesh* {
            if (level >= m_levelCount) {
                return nullptr;
            }
            return level == 0 && m_meshes[0] == nullptr ? rendererMesh : m_meshes[level].get();
        };
        std::size_t count = 0;
        if (!m_selection.IsFading()) {
            if (const Mesh* const mesh = findLevelMesh(m_selection.m_level)) {
                outLevels[count++] = LodDrawLevel{ mesh, m_selection.m_level, 0.0f, false };
            }
            return count;
        }
        // 替わり目の帯の中: 細かい側は閾が m_fade 以上の画素、粗い側は閾が m_fade より小さい画素を描く（LodDither.hlsli）。割合の小さい方は影などに入れない
        const bool isCoarseDominant = m_selection.m_fade >= 0.5f; // LodSelection::GetDominantLevel と同じ決まり
        if (const Mesh* const fine = findLevelMesh(m_selection.m_level)) {
            outLevels[count++] = LodDrawLevel{ fine, m_selection.m_level, -m_selection.m_fade, isCoarseDominant };
        }
        if (const Mesh* const coarse = findLevelMesh(m_selection.m_fadeLevel)) {
            outLevels[count++] = LodDrawLevel{ coarse, m_selection.m_fadeLevel, m_selection.m_fade, !isCoarseDominant };
        }
        return count;
    }

    void LodGroup::OnStart() {
        if (GetGameObject().FindComponent<Animator>() != nullptr) {
            ENGINE_LOG_WARN(std::format("LodGroup on '{}': skinned meshes (with an Animator) do not use LOD levels yet; the MeshRenderer draws its own mesh while it is skinned.",
                GetGameObject().GetName()));
        }
    }

    LodSelection LodGroup::SelectLevel(float screenHeight) const {
        // 段が無ければ、いつも段 0（MeshRenderer の Mesh）。固定した段は帯なし（段の数以上は描かない）
        if (m_levelCount == 0) {
            return LodSelection{};
        }
        if (m_forcedLevel.has_value()) {
            LodSelection forced;
            forced.m_level = *m_forcedLevel < GetLevelCount() ? *m_forcedLevel : kLodCulled;
            return forced;
        }
        return SelectLodLevelUnchecked(screenHeight, GetLevelScreenHeights(), m_fadeWidth); // 境の列は、置くときに確かめてある
    }

    void LodGroup::Level::Describe(TypeBuilder<Level>& t) {
        t.Field("mesh", &Level::m_mesh).Label("Mesh", "Mesh");
        t.Field("screenHeight", &Level::m_screenHeight).Label("境", "Screen height").Range(0.0, 1.0);
    }

    void LodGroup::Describe(TypeBuilder<LodGroup>& t) {
        // 段の配列（Mesh と境の組。エンジン化の E2 ②）。段の Mesh → 境の順に入れる（境の列が使えなければ、段の Mesh だけ入れて既定の境のまま。SetLevelScreenHeights の Error）。
        // 段が無い列は入れない（段なしのまま）。インスペクターでは直さない（境は OnDebugGui の欄で直す）。コードとしてコピーは BuildDebugCode が出すので書かない
        t.Property("levels",
             [](const LodGroup& group) {
                 std::vector<Level> levels;
                 for (std::size_t i = 0; i < group.m_levelCount; ++i) {
                     levels.push_back({ group.m_meshes[i], group.m_screenHeights[i] });
                 }
                 return levels;
             },
             [](LodGroup& group, std::vector<Level> levels) {
                 if (levels.empty()) {
                     return;
                 }
                 std::vector<std::shared_ptr<Mesh>> meshes;
                 std::vector<float> heights;
                 for (Level& level : levels) {
                     meshes.push_back(std::move(level.m_mesh));
                     heights.push_back(level.m_screenHeight);
                 }
                 if (group.SetLevels(meshes)) {
                     static_cast<void>(group.SetLevelScreenHeights(heights));
                 }
             })
            .Label("段", "Levels")
            .InspectorReadOnly()
            .NoCode();
        // 帯の幅と段の固定は、段があるときだけ出す（段が無ければ使わない。保存はいつもする）
        ENGINE_PROPERTY(t, "fadeWidth", GetFadeWidth, SetFadeWidth)
            .Label("替わり目の帯の幅", "Fade width")
            .Speed(kFadeWidthDragSpeed)
            .Range(0.0, 1.0)
            .VisibleIf([](const LodGroup& group) { return group.GetLevelCount() > 0; });
        // 段の固定は、印を外すと固定しない（std::nullopt）。段の数以上は「描かない」と同じなので、選ぶ欄は段 0〜kMaxLodLevels − 1 と「描かない」（kLodCulled）
        std::vector<FieldEnumItem> levels;
        for (std::uint32_t level = 0; level < kMaxLodLevels; ++level) {
            const std::string text = std::to_string(level);
            levels.push_back(EnumItem(level, text, "段 " + text, "Level " + text));
        }
        levels.push_back(EnumItem(kLodCulled, "kLodCulled", "描かない", "Culled"));
        ENGINE_PROPERTY(t, "forcedLevel", GetForcedLevel, SetForcedLevel)
            .Label("段の固定", "Forced level")
            .Enum(std::move(levels))
            .VisibleIf([](const LodGroup& group) { return group.GetLevelCount() > 0; });
    }

#if ENGINE_DEBUG_TOOLS
    namespace {
        constexpr float kScreenHeightDragSpeed = 0.002f;

        /// @brief 段の番号の文（描かないなら「描かない」）。
        [[nodiscard]] std::string ToLevelText(std::uint32_t level, DebugLanguage language) {
            return level == kLodCulled ? std::string(SelectDebugText(language, "描かない", "culled")) : std::to_string(level);
        }
    } // namespace

    void LodGroup::OnDebugGui(IDebugGui& gui) {
        // 帯の幅と段の固定は欄の表（Describe）が出す。ここは数の変わる段の一覧（段の数、三角形の数、境）と、今の段（読むだけ）
        const DebugLanguage language = gui.GetLanguage();
        if (m_levelCount == 0) {
            // 段を作る（元のファイルから働き手で 50・25・10 % の段を作り、置き場に残す。できたら段にする。DOD-2 の ⑥）
            const MeshRenderer* const renderer = GetGameObject().FindComponent<MeshRenderer>();
            const Mesh* const mesh = renderer != nullptr ? renderer->FindMesh() : nullptr;
            if (mesh != nullptr) {
                AssetManager& assets = GetServices().GetAssetManager();
                if (m_waitingBuildMeshId != mesh->GetId()) {
                    m_waitingBuildMeshId = 0; // 待っている間に Mesh を替えたら、前の頼みの段は使わない
                }
                if (assets.IsMeshLodBuildPending(*mesh)) {
                    gui.ShowText(SelectDebugText(language, "段を作っています…", "Building LOD levels..."));
                }
                else if (m_waitingBuildMeshId != 0) {
                    m_waitingBuildMeshId = 0;
                    (void)SetLevelsFromMesh(mesh); // 作れなかったときは、理由のログが出ていて、段なしのまま
                }
                else if (!mesh->GetLodMeshes().empty()) {
                    if (gui.Button(SelectDebugText(language, "読み込んだ段を使う###UseLodLevels", "Use loaded LOD levels"))) {
                        (void)SetLevelsFromMesh(mesh);
                    }
                }
                else {
                    // 作る段の数と、段ごとの割合（元の三角形に対する %。粗い段ほど小さく。問 6）
                    constexpr std::array<const char*, kMaxLodLevels - 1> kLevelCountItems{ "1", "2", "3", "4", "5", "6", "7" };
                    int levelCountIndex = m_buildLevelCount - 1;
                    if (gui.EditChoice(SelectDebugText(language, "作る段の数###BuildLodCount", "Levels to build"), levelCountIndex, kLevelCountItems)) {
                        m_buildLevelCount = levelCountIndex + 1;
                    }
                    MeshLodBuildSettings settings;
                    settings.m_ratios.clear();
                    for (int level = 0; level < m_buildLevelCount; ++level) {
                        float& ratio = m_buildRatios[static_cast<std::size_t>(level)];
                        float percent = ratio * 100.0f;
                        const std::string label = std::format("{} {} (%)###BuildLodRatio{}", SelectDebugText(language, "段の割合", "Level ratio"), level + 1, level);
                        if (gui.Edit(label.c_str(), percent, kBuildRatioDragSpeed, kMinBuildRatioPercent, kMaxBuildRatioPercent)) {
                            ratio = percent / 100.0f;
                        }
                        settings.m_ratios.push_back(ratio);
                    }
                    if (!IsValidMeshLodBuildSettings(settings)) {
                        gui.ShowText(SelectDebugText(language, "割合は、粗い段ほど小さくしてください", "Each level's ratio must be smaller than the previous one"));
                    }
                    else if (gui.Button(SelectDebugText(language, "段を作る###BuildLodLevels", "Build LOD levels"))) {
                        m_waitingBuildMeshId = assets.RequestMeshLods(*mesh, std::move(settings)) ? mesh->GetId() : 0;
                    }
                }
            }
            gui.ShowText(SelectDebugText(language, "（段なし。MeshRenderer の Mesh をいつも描く）", "(no levels; the MeshRenderer mesh is always drawn)"));
            return;
        }
        gui.ShowValue(SelectDebugText(language, "段の数###Levels", "Levels"), static_cast<int>(m_levelCount));
        // 段ごとの境（直せる。直した列が使えなければ戻す）と三角形の数
        for (std::size_t level = 0; level < m_levelCount; ++level) {
            const Mesh* const mesh = m_meshes[level].get();
            const std::string meshText = mesh != nullptr ? std::format("{}", mesh->GetIndexCount() / 3)
                                                         : std::string(level == 0 ? SelectDebugText(language, "MeshRenderer の Mesh", "MeshRenderer mesh") : SelectDebugText(language, "なし", "none"));
            gui.ShowText(std::format("{} {}: {} {}", SelectDebugText(language, "段", "Level"), level, SelectDebugText(language, "三角形", "triangles"), meshText).c_str());
            std::vector<float> edited(m_screenHeights.begin(), m_screenHeights.begin() + static_cast<std::ptrdiff_t>(m_levelCount));
            const std::string label = std::format("{} {}###LodScreenHeight{}", SelectDebugText(language, "境", "Screen height"), level, level);
            if (gui.Edit(label.c_str(), edited[level], kScreenHeightDragSpeed, 0.0f, 1.0f) && AreValidLodScreenHeights(edited)) {
                std::ranges::copy(edited, m_screenHeights.begin());
            }
        }
        // 今の段（描くカメラから選んだ段。編集用の視点も同じ段で描く）
        const std::string screenText = std::isfinite(m_screenHeight) ? std::format("{:.4f}", m_screenHeight) : std::string(SelectDebugText(language, "（カメラが中か、無い）", "(camera inside or none)"));
        gui.ShowText(std::format("{}: {}", SelectDebugText(language, "画面の大きさ（描くカメラから）", "Screen height (from the drawing camera)"), screenText).c_str());
        std::string selectionText = std::format("{}: {}", SelectDebugText(language, "今の段", "Current level"), ToLevelText(m_selection.m_level, language));
        if (m_selection.IsFading()) {
            selectionText += std::format(" → {} ({:.2f})", ToLevelText(m_selection.m_fadeLevel, language), m_selection.m_fade);
        }
        gui.ShowText(selectionText.c_str());
    }

    DebugCode LodGroup::BuildDebugCode() const {
        DebugCode code;
        if (m_levelCount > 0) {
            std::string list;
            for (std::size_t level = 0; level < m_levelCount; ++level) {
                list += (level == 0 ? "" : ", ") + ToCodeLiteral(m_screenHeights[level]);
            }
            code.m_calls.push_back("SetLevelScreenHeights(std::array{ " + list + " })");
        }
        // 段の Mesh はコードにできないので、三角形の数をコメントにする
        for (std::size_t level = 0; level < m_levelCount; ++level) {
            const Mesh* const mesh = m_meshes[level].get();
            code.m_comments.push_back(mesh != nullptr ? std::format("段 {} の Mesh: 三角形 {}", level, mesh->GetIndexCount() / 3)
                                                      : std::format("段 {} の Mesh: {}", level, level == 0 ? "MeshRenderer の Mesh" : "なし"));
        }
        return code;
    }
#endif

    ENGINE_REGISTER_COMPONENT(LodGroup, "Rendering");
} // namespace Engine
