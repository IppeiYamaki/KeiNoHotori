#include "Engine/DebugTools/SceneFileCommands.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <typeinfo>
#include <utility>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/DebugTools/EditorMenu.h"
#include "Engine/DebugTools/MaterialEditRecorder.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Scene/DataScene.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/PrefabLibrary.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/SceneManager.h"
#include "Engine/Scene/Serialization/MaterialFile.h"
#include "Engine/Scene/Serialization/SceneFile.h"
#include "Engine/Utility/Json.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        /// @brief 名前の長さの上限（文字）。
        constexpr std::size_t kMaxAssetNameLength = 64;
        /// @brief 確かめの窓の文を折り返す幅（字の大きさの倍）。
        constexpr float kConfirmWrapInFonts = 32.0f;
        constexpr const char* kNamePromptId = "###SceneFileNamePrompt";
        /// @brief Material の資産のパス（Assets からの相対。Materials/<名前>.material.json）。
        [[nodiscard]] std::filesystem::path MakeMaterialAssetPath(const std::string& name) {
            return std::filesystem::path(L"Materials") / TryUtf8ToPath(name + ".material.json").value_or(std::filesystem::path());
        }
        /// @brief 「作る → Material」の既定の中身（計画の問 7 の A）: 標準の Pbr、白、金属 0、粗さ 0.5（ほかは Material の既定の値）。
        constexpr const char* kNewMaterialShaderName = "Pbr";
        constexpr float kNewMaterialMetallic = 0.0f;
        constexpr float kNewMaterialRoughness = 0.5f;
        constexpr const char* kUnsavedConfirmId = "###SceneFileUnsavedConfirm";
        constexpr const char* kKeptEditDiscardId = "###SceneFileKeptEditDiscard";
        constexpr const char* kMaterialBlockedId = "###SceneFileMaterialBlocked";
        constexpr const char* kSaveQuitResultId = "###SceneFileSaveQuitResult";
        /// @brief 再生中の「保存して終わる」で、止まり切るのを待つフレームの上限（ふつうは次のフレームで済む）。
        constexpr int kMaxSaveQuitWaitFrames = 60;
        /// @brief 切り替えの確かめに並べる Material の名前の数の上限（超えた分は数だけ出す）。
        constexpr std::size_t kMaxListedMaterialEdits = 5;

        /// @brief path（Assets からの相対）を、生きている Material の資産が使っているか（ファイルが無くても。新しい Material の名前の確かめ。C3）。
        [[nodiscard]] bool IsLiveMaterialAssetPath(const AssetManager& assets, const std::filesystem::path& path) {
            for (const auto& [livePath, material] : assets.CollectMaterialAssets()) {
                if (livePath == path) {
                    return true;
                }
            }
            return false;
        }

        /// @brief 今の場面のデータの Scene（C++ の場面なら nullptr）。
        [[nodiscard]] DataScene* FindDataScene(Scene* scene) { return dynamic_cast<DataScene*>(scene); }

        /// @brief 確かめの窓に並べる Material の名前（上限を超えた分は数だけ）。
        [[nodiscard]] std::string JoinMaterialNames(const std::vector<std::filesystem::path>& paths, DebugLanguage language) {
            std::string names;
            for (std::size_t i = 0; i < paths.size() && i < kMaxListedMaterialEdits; ++i) {
                names += (i == 0 ? "" : SelectDebugText(language, "、", ", ")) + PathToUtf8(paths[i].stem().stem());
            }
            if (paths.size() > kMaxListedMaterialEdits) {
                names += std::format("{}{}", SelectDebugText(language, "、ほか ", ", and "), paths.size() - kMaxListedMaterialEdits);
            }
            return names;
        }

        /// @brief C++ の場面のクラスの名前（MSVC の "class Game::DemoScene" から "class " と名前空間を外す）。
        [[nodiscard]] std::string GetSceneClassName(const Scene& scene) {
            std::string_view name = typeid(scene).name();
            constexpr std::string_view kClassKeyword = "class ";
            if (name.starts_with(kClassKeyword)) {
                name.remove_prefix(kClassKeyword.size());
            }
            if (const std::size_t colon = name.rfind("::"); colon != std::string_view::npos) {
                name.remove_prefix(colon + 2);
            }
            return std::string(name);
        }

        /// @brief 2 つの文字が、CR（\r）を除けば同じか（git の autocrlf で CRLF になったファイルや、メモ帳で保存したファイルを、LF で書く JSON と同じと見る）。
        /// @brief material が戻せない Material（R5）の物か（今の物か、▷ の時の写しの物。MaterialPlaySnapshot の表を見る。M2）。
        [[nodiscard]] bool IsFailedMaterial(const MaterialPlaySnapshot& edits, const std::shared_ptr<Material>& material) {
            return std::ranges::any_of(edits.GetFailures(), [&material](const MaterialPlaySnapshot::Failure& failure) {
                return failure.m_material.lock() == material || (failure.m_entry && failure.m_entry->m_material.lock() == material);
            });
        }

        [[nodiscard]] bool EqualsIgnoringCarriageReturns(std::string_view left, std::string_view right) {
            std::size_t l = 0;
            std::size_t r = 0;
            while (true) {
                while (l < left.size() && left[l] == '\r') {
                    ++l;
                }
                while (r < right.size() && right[r] == '\r') {
                    ++r;
                }
                if (l == left.size() || r == right.size()) {
                    return l == left.size() && r == right.size();
                }
                if (left[l] != right[r]) {
                    return false;
                }
                ++l;
                ++r;
            }
        }
    } // namespace

    SceneFileCommands::SceneFileCommands(DebugImGuiSystem& imGuiSystem, AssetManager& assets, AssetFileStore store, std::vector<std::string> recentScenes, Hooks hooks)
        : m_imGuiSystem(&imGuiSystem)
        , m_assets(&assets)
        , m_store(std::move(store))
        , m_recentScenes(std::move(recentScenes))
        , m_hooks(std::move(hooks)) {}

    SceneFileCommands::~SceneFileCommands() = default;

    std::filesystem::path SceneFileCommands::MakeScenePath(const std::string& name) { return std::filesystem::path(L"Scenes") / TryUtf8ToPath(name + ".scene.json").value_or(std::filesystem::path()); }

    bool SceneFileCommands::IsValidAssetName(const std::string& name) {
        if (name.empty() || name.size() > kMaxAssetNameLength) {
            return false;
        }
        return std::ranges::all_of(name, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; });
    }

    std::string SceneFileCommands::MakeNewSceneText() {
        // カメラ（少し上から見下ろす）と平行光源（斜め上から）だけ。ID は作るたびに同じでよい（読み込むときに重なれば Scene が新しい ID にする）
        return R"({
  "format": "fw12_scene",
  "version": 1,
  "data": {
    "objects": [
      {
        "id": "0000000000000001", "name": "MainCamera", "active": true, "parent": null,
        "transform": { "position": [0.0, 2.0, -6.0], "rotation": [0.0871557, 0.0, 0.0, 0.9961947], "scale": [1.0, 1.0, 1.0] },
        "components": [ { "type": "Engine::CameraComponent", "enabled": true, "fields": {} } ]
      },
      {
        "id": "0000000000000002", "name": "DirectionalLight", "active": true, "parent": null,
        "transform": { "position": [0.0, 10.0, 0.0], "rotation": [0.4226183, 0.0, 0.0, 0.9063078], "scale": [1.0, 1.0, 1.0] },
        "components": [ { "type": "Engine::LightComponent", "enabled": true, "fields": { "type": "Directional" } } ]
      }
    ]
  }
}
)";
    }

    void SceneFileCommands::RegisterMenuItems(EditorMenu& menu) {
        const auto isStopped = [this] { return m_hooks.m_isStopped(); };
        const auto canWrite = [this] { return m_hooks.m_isStopped() && m_store.IsWritable() && m_hooks.m_sceneManager().FindCurrent() != nullptr; };
        menu.AddItem({ .m_menu = EditorMenuKind::File, .m_label = "新しい Scene", .m_labelEnglish = "New scene", .m_shortcut = "Ctrl+N", .m_order = 10,
            .m_onSelected = [this] { RunAfterUnsavedCheck([this] { NewScene(); }); }, .m_isEnabled = isStopped });
        menu.AddItem({ .m_menu = EditorMenuKind::File, .m_label = "開く", .m_labelEnglish = "Open", .m_shortcut = "Ctrl+O", .m_order = 20,
            .m_onSelected = [this] { m_hooks.m_revealScenesFolder(); } });
        menu.AddItem({ .m_menu = EditorMenuKind::File, .m_label = "保存", .m_labelEnglish = "Save", .m_shortcut = "Ctrl+S", .m_order = 30, .m_hasSeparatorBefore = true,
            .m_onSelected = [this] { SaveFromShortcut(); }, .m_isEnabled = canWrite });
        menu.AddItem({ .m_menu = EditorMenuKind::File, .m_label = "名前を付けて保存", .m_labelEnglish = "Save as", .m_shortcut = "Ctrl+Shift+S", .m_order = 40,
            .m_onSelected = [this] { OpenNamePrompt(NamePurpose::SaveSceneAs); }, .m_isEnabled = [this, canWrite] { return canWrite() && !IsEditingPrefab(); } });
        // 最近の Scene（無くなったファイルは出さない）
        menu.AddItem({ .m_menu = EditorMenuKind::File, .m_subMenu = "最近の Scene", .m_subMenuEnglish = "Recent scenes", .m_order = 50,
            .m_showContents = [this](DebugLanguage language) {
                bool hasAny = false;
                for (const std::string& recent : std::vector<std::string>(m_recentScenes)) {
                    const std::optional<std::filesystem::path> path = TryUtf8ToPath(recent);
                    if (!path || !m_store.Exists(*path)) {
                        continue;
                    }
                    hasAny = true;
                    if (ImGui::MenuItem(recent.c_str(), nullptr, false, m_hooks.m_isStopped())) {
                        const std::filesystem::path target = *path;
                        RunAfterUnsavedCheck([this, target] { OpenSceneFile(target); });
                    }
                }
                if (!hasAny) {
                    ImGui::TextDisabled("%s", SelectDebugText(language, "（無し）", "(none)"));
                }
            } });
        menu.AddItem({ .m_menu = EditorMenuKind::File, .m_label = "Material の確かめ", .m_labelEnglish = "Material check", .m_order = 60, .m_hasSeparatorBefore = true,
            .m_onSelected = [this] { OpenKeptEditsWindow(); }, .m_isEnabled = isStopped });
    }

    void SceneFileCommands::HandleShortcuts() {
        const ImGuiIO& io = ImGui::GetIO();
        // 文字を打っている間、右ボタンの飛行の間（右ボタン + W / A / S / D）、確かめの窓の間は読まない
        if (IsConfirmingQuitWhilePlaying() || io.WantTextInput || !io.KeyCtrl || io.KeyAlt || io.MouseDown[ImGuiMouseButton_Right] || m_namePurpose != NamePurpose::None || m_pendingAction) {
            return;
        }
        const bool isStopped = m_hooks.m_isStopped();
        if (ImGui::IsKeyPressed(ImGuiKey_S, false) && isStopped && m_store.IsWritable()) {
            if (io.KeyShift) {
                if (!IsEditingPrefab()) {
                    OpenNamePrompt(NamePurpose::SaveSceneAs);
                }
            }
            else {
                SaveFromShortcut();
            }
        }
        else if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_N, false) && isStopped) {
            RunAfterUnsavedCheck([this] { NewScene(); });
        }
        else if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_O, false)) {
            m_hooks.m_revealScenesFolder();
        }
    }

    bool SceneFileCommands::CanSaveCurrentScene() const {
        const DataScene* dataScene = FindDataScene(m_hooks.m_sceneManager().FindCurrent());
        return m_hooks.m_isStopped() && m_store.IsWritable() && dataScene != nullptr && !dataScene->GetPath().empty();
    }

    bool SceneFileCommands::IsEditingPrefab() const {
        const DataScene* dataScene = FindDataScene(m_hooks.m_sceneManager().FindCurrent());
        return dataScene != nullptr && dataScene->GetKind() == DataSceneKind::Prefab;
    }

    bool SceneFileCommands::SaveCurrentScene() {
        Scene* const scene = m_hooks.m_sceneManager().FindCurrent();
        if (scene == nullptr || !m_hooks.m_isStopped() || !m_store.IsWritable()) {
            return false;
        }
        if (StopSaveForMaterials()) {
            return false;
        }
        DataScene* const dataScene = FindDataScene(scene);
        if (dataScene != nullptr && dataScene->GetKind() == DataSceneKind::Prefab) {
            // プレハブの編集の場面は、プレハブの木だけを書く（足したカメラと光は書かない。エンジン化の E2 ⑥）
            const GameObject* root = dataScene->FindPrefabRoot();
            if (root == nullptr) {
                ENGINE_LOG_ERROR(std::format("failed: the prefab {} is not saved because it must have exactly one root object.", PathToUtf8(dataScene->GetPath())));
                return false;
            }
            JsonValue json = WritePrefabJson(*root);
            if (!WriteAssetText(dataScene->GetPath(), WriteJson(json, JsonWriteStyle::Pretty))) {
                return false;
            }
            // 覚えているプレハブを書いた物に替える（戻った場面の置いた物は、新しいプレハブから作り直す）
            static_cast<void>(scene->GetServices().GetPrefabs().LoadFromJson(dataScene->GetPath(), std::move(json)));
            SaveMaterialAssets();
            m_hooks.m_setUnsavedEdits(false);
            ENGINE_LOG_INFO(std::format("Saved the prefab {}.", PathToUtf8(dataScene->GetPath())));
            if (m_hooks.m_refreshMaterialEdits) {
                m_hooks.m_refreshMaterialEdits(); // 書けた物は、残した編集から外れる
            }
            return true;
        }
        if (dataScene == nullptr || dataScene->GetPath().empty()) {
            // C++ の場面と名前の無い場面は、名前を付けて保存する（問 9 の A）
            OpenNamePrompt(NamePurpose::SaveSceneAs);
            return false;
        }
        if (!WriteScene(*scene, dataScene->GetPath())) {
            return false;
        }
        AddRecent(dataScene->GetPath());
        if (m_hooks.m_refreshMaterialEdits) {
            m_hooks.m_refreshMaterialEdits(); // 書けた物は、残した編集から外れる
        }
        return true;
    }

    bool SceneFileCommands::IsSaveBlockedByMaterials() const {
        const MaterialPlaySnapshot* const edits = FindMaterialEdits();
        return edits != nullptr && edits->CountBlockingFailures() > 0;
    }

    bool SceneFileCommands::StopSaveForMaterials() {
        if (!IsSaveBlockedByMaterials()) {
            return false;
        }
        ENGINE_LOG_WARN("The scene was not saved because some material assets in use could not be restored. Choose their values first (File > Material check).");
        m_shouldOpenMaterialBlocked = true;
        return true;
    }

    bool SceneFileCommands::WriteAssetText(const std::filesystem::path& path, std::string_view text) {
        if (!m_store.TryWriteText(path, text)) {
            return false;
        }
        // 書いたファイル（新しい Scene、Material、プレハブ）を、プロジェクトの窓の木と「場面」の一覧に出す
        if (m_hooks.m_onFilesWritten) {
            m_hooks.m_onFilesWritten();
        }
        return true;
    }

    bool SceneFileCommands::WriteScene(Scene& scene, const std::filesystem::path& path) {
        SceneWriteReport report;
        const JsonValue json = WriteSceneJson(scene, &report);
        if (!WriteAssetText(path, WriteJson(json, JsonWriteStyle::Pretty))) {
            return false;
        }
        SaveMaterialAssets();
        m_hooks.m_setUnsavedEdits(false);
        ENGINE_LOG_INFO(std::format("Saved the scene to {} ({} objects, {} components).", PathToUtf8(path), report.m_objectCount, report.m_componentCount));
        return true;
    }

    std::vector<std::pair<std::filesystem::path, std::string>> SceneFileCommands::CollectChangedMaterialTexts() const {
        std::vector<std::pair<std::filesystem::path, std::string>> changed;
        AssetFieldReferences references(*m_assets);
        for (const auto& [path, material] : m_assets->CollectMaterialAssets()) {
            std::string text = WriteJson(WriteMaterialAssetJson(*material, &references), JsonWriteStyle::Pretty);
            const std::optional<std::string> current = m_store.TryReadText(path);
            if (!current || !EqualsIgnoringCarriageReturns(*current, text)) {
                changed.emplace_back(path, std::move(text));
            }
        }
        return changed;
    }

    SceneFileCommands::QuitMaterials SceneFileCommands::CollectQuitMaterials() const {
        QuitMaterials materials;
        const MaterialPlaySnapshot* const edits = FindMaterialEdits();
        if (!m_hooks.m_isStopped || m_hooks.m_isStopped()) {
            if (m_assets != nullptr && m_store.IsWritable()) {
                for (auto& [path, text] : CollectChangedMaterialTexts()) {
                    materials.m_unsavedPaths.push_back(std::move(path));
                }
            }
        }
        else if (edits != nullptr) {
            materials.m_unsavedPaths = edits->CollectEditedAtPlayStart(); // 再生中に変わった値は □ で戻るので、▷ の時に違った物だけ
        }
        if (edits != nullptr) {
            materials.m_keptEditCount = edits->CountDetachedEdits();
            materials.m_failureCount = edits->GetFailures().size();
        }
        return materials;
    }

    void SceneFileCommands::SaveFromShortcut() {
        // インスペクターに Material の資産を出していれば、先にその Material を書く（場面の種類によらない。M2。問 5 の A）
        const std::shared_ptr<Material> inspected = m_hooks.m_inspectedMaterial ? m_hooks.m_inspectedMaterial() : nullptr;
        if (inspected != nullptr) {
            if (SaveMaterialAsset(inspected) == MaterialSaveResult::Blocked) {
                return;
            }
            // C++ の場面と名前の無い場面は、Material だけを書いて終わる（押すたびに「名前を付けて保存」の窓を出さない。M2 の主の答え）
            const DataScene* const dataScene = FindDataScene(m_hooks.m_sceneManager().FindCurrent());
            if (dataScene == nullptr || dataScene->GetPath().empty()) {
                return;
            }
        }
        static_cast<void>(SaveCurrentScene());
    }

    std::optional<std::pair<std::filesystem::path, std::string>> SceneFileCommands::MakeMaterialAssetText(const std::shared_ptr<Material>& material) const {
        if (material == nullptr || m_assets == nullptr) {
            return std::nullopt;
        }
        const JsonValue reference = m_assets->FindAssetReference(AssetKind::Material, material.get());
        const std::optional<std::filesystem::path> path = reference.IsString() ? TryUtf8ToPath(reference.GetString()) : std::nullopt;
        if (!path || path->empty()) {
            return std::nullopt;
        }
        AssetFieldReferences references(*m_assets);
        return std::pair(*path, WriteJson(WriteMaterialAssetJson(*material, &references), JsonWriteStyle::Pretty));
    }

    bool SceneFileCommands::IsMaterialAssetUnsaved(const std::shared_ptr<Material>& material) const {
        const std::optional<std::pair<std::filesystem::path, std::string>> asset = MakeMaterialAssetText(material);
        if (!asset) {
            return false;
        }
        const std::optional<std::string> current = m_store.TryReadText(asset->first);
        return !current || !EqualsIgnoringCarriageReturns(*current, asset->second);
    }

    SceneFileCommands::MaterialSaveResult SceneFileCommands::SaveMaterialAsset(const std::shared_ptr<Material>& material) {
        const std::optional<std::pair<std::filesystem::path, std::string>> asset = MakeMaterialAssetText(material);
        if (!asset) {
            ENGINE_LOG_WARN("The material was not saved because it is not a material asset (save it as an asset first).");
            return MaterialSaveResult::NotAsset;
        }
        if (!CanSaveMaterialAsset()) {
            ENGINE_LOG_WARN(std::format("The material asset {} was not saved because material assets are saved only while stopped, to a writable Assets folder.", PathToUtf8(asset->first)));
            return MaterialSaveResult::Failed;
        }
        // 戻せない Material（R5）は、値を選ぶまで書かない（場面の保存と同じ）
        if (const MaterialPlaySnapshot* const edits = FindMaterialEdits(); edits != nullptr && IsFailedMaterial(*edits, material)) {
            ENGINE_LOG_WARN(std::format("The material asset {} was not saved because it could not be restored. Choose its values first (File > Material check).", PathToUtf8(asset->first)));
            m_shouldOpenMaterialBlocked = true;
            return MaterialSaveResult::Blocked;
        }
        if (const std::optional<std::string> current = m_store.TryReadText(asset->first); current && EqualsIgnoringCarriageReturns(*current, asset->second)) {
            return MaterialSaveResult::Unchanged;
        }
        if (!WriteAssetText(asset->first, asset->second)) {
            return MaterialSaveResult::Failed;
        }
        ENGINE_LOG_INFO(std::format("Saved the material asset {}.", PathToUtf8(asset->first)));
        if (m_hooks.m_refreshMaterialEdits) {
            m_hooks.m_refreshMaterialEdits(); // 書けた物は、残した編集から外れる
        }
        return MaterialSaveResult::Saved;
    }

    void SceneFileCommands::SaveMaterialAssets() {
        // 生きている Material の資産のうち、ファイルの中身と違う物だけを書く（資産ごとの印は持たない。問 ⑤-3 の A）
        for (const auto& [path, text] : CollectChangedMaterialTexts()) {
            if (WriteAssetText(path, text)) {
                ENGINE_LOG_INFO(std::format("Saved the material asset {}.", PathToUtf8(path)));
            }
        }
    }

    void SceneFileCommands::AddRecent(const std::filesystem::path& path) {
        const std::string text = WideToUtf8(path.generic_wstring());
        std::erase(m_recentScenes, text);
        m_recentScenes.insert(m_recentScenes.begin(), text);
        constexpr std::size_t kMaxRecent = 5;
        if (m_recentScenes.size() > kMaxRecent) {
            m_recentScenes.resize(kMaxRecent);
        }
    }

    void SceneFileCommands::OpenSceneFile(const std::filesystem::path& path) {
        if (RequestSceneFile(m_hooks.m_sceneManager(), *m_assets, path)) {
            AddRecent(path);
        }
    }

    void SceneFileCommands::NewScene() {
        // 名前の無いデータの Scene（保存は名前を付けて保存になる）
        std::optional<JsonValue> json = TryParseJson(MakeNewSceneText());
        m_hooks.m_sceneManager().Request(std::make_unique<DataScene>(std::filesystem::path(), std::move(json)));
    }

    void SceneFileCommands::RunAfterUnsavedCheck(std::function<void()> action) {
        if (m_hooks.m_refreshMaterialEdits) {
            m_hooks.m_refreshMaterialEdits(); // 場面を替える前に、停止の間の Material の編集を写しに取り直す
        }
        // 場面が使っていて、保存していない Material の編集（段 1b。場面の印が無くても確かめる）
        ClearPendingMaterialEdits();
        if (m_hooks.m_isStopped()) {
            if (MaterialPlaySnapshot* const edits = FindMaterialEdits()) {
                for (MaterialPlaySnapshot::AttachedEdit& edit : edits->CollectAttachedEdits()) {
                    m_pendingMaterialEditPaths.push_back(std::move(edit.m_path));
                    m_pendingMaterialEditObjects.push_back(std::move(edit.m_material));
                }
            }
        }
        if ((!m_hooks.m_hasUnsavedEdits() && m_pendingMaterialEditObjects.empty()) || !m_hooks.m_isStopped()) {
            ClearPendingMaterialEdits();
            action();
            return;
        }
        m_pendingAction = std::move(action);
        m_isQuitPending = false;
        m_isQuitUndecided = false;
        m_shouldOpenUnsavedConfirm = true;
    }

    void SceneFileCommands::RequestQuit() {
        // もう終わる確かめをしている間は、何度頼まれても 1 つ
        if (IsConfirmingQuitWhilePlaying() || (m_pendingAction && m_isQuitPending)) {
            return;
        }
        // Material だけの変更も確かめる（C++ の場面でも。R7）
        const bool isStopped = !m_hooks.m_isStopped || m_hooks.m_isStopped(); // 口が無ければ停止として扱う（窓なしの試しの一部）
        const EditorQuitCheck check = AddMaterialEditsToQuitCheck(m_hooks.m_quitCheck(), isStopped, CollectQuitMaterials().HasAny());
        if (check == EditorQuitCheck::Quit) {
            m_hooks.m_scheduleQuit();
            return;
        }
        AskBeforeQuit(check, false);
    }

    void SceneFileCommands::AskBeforeQuitUndecided(EditorQuitCheck check) { AskBeforeQuit(check, true); }

    void SceneFileCommands::CancelConfirm() {
        m_pendingAction = nullptr;
        ClearPendingMaterialEdits();
        if (std::exchange(m_isConfirmingPlayingQuit, false)) {
            m_hooks.m_setPlayHeld(false);
        }
    }

    void SceneFileCommands::ContinueWithoutSaving(MaterialEditChoice materialEdits) {
        if (std::exchange(m_isConfirmingPlayingQuit, false)) {
            m_hooks.m_quit();
            return;
        }
        const std::vector<std::weak_ptr<Material>> shownEdits = std::move(m_pendingMaterialEditObjects);
        ClearPendingMaterialEdits();
        if (const std::function<void()> action = std::exchange(m_pendingAction, nullptr)) {
            m_hooks.m_setUnsavedEdits(false); // 保存しないで行うときも、行った後の場面には持ち越さない
            action();
            // 捨てるのは切り替えた後（前に捨てると、生きている物の編集を消してしまう）。消えた物だった編集だけを捨てる
            MaterialPlaySnapshot* const edits = FindMaterialEdits();
            if (materialEdits == MaterialEditChoice::Discard && edits != nullptr && !shownEdits.empty()) {
                edits->DiscardDetachedEditsOf(shownEdits);
            }
        }
    }

    MaterialPlaySnapshot* SceneFileCommands::FindMaterialEdits() const { return m_hooks.m_materialEdits ? m_hooks.m_materialEdits() : nullptr; }

    void SceneFileCommands::ClearPendingMaterialEdits() {
        m_pendingMaterialEditPaths.clear();
        m_pendingMaterialEditObjects.clear();
    }

    void SceneFileCommands::OpenKeptEditsWindow() {
        m_isKeptEditsWindowOpen = true;
        m_shouldRecheckKeptEdits = true;
        m_keptEditMessage.clear();
    }

    void SceneFileCommands::TrackKeptEdits() {
        const MaterialPlaySnapshot* const edits = FindMaterialEdits();
        const std::size_t count = edits != nullptr ? edits->CountDetachedEdits() + edits->GetFailures().size() : 0; // 戻せない物も数える（R5 の段 3）
        if (count > m_lastDetachedEditCount) {
            OpenKeptEditsWindow(); // 増えた時だけ 1 回開く（閉じても、次に増えるまで開かない）
        }
        m_lastDetachedEditCount = count;
    }

    void SceneFileCommands::AskBeforeQuit(EditorQuitCheck check, bool isUndecided) {
        m_isQuitUndecided = isUndecided;
        ClearPendingMaterialEdits(); // 切り替えの物は捨てる（終わる時の Material は、m_quitMaterials で出す。R7）
        m_quitMaterials = CollectQuitMaterials();
        m_quitHasSceneEdits = isUndecided || m_hooks.m_quitCheck() != EditorQuitCheck::Quit;
        ENGINE_LOG_INFO("Waiting for a choice about unsaved changes before closing.");
        if (check == EditorQuitCheck::Editing) {
            m_pendingAction = m_hooks.m_quit;
            m_isQuitPending = true;
            m_shouldOpenUnsavedConfirm = true;
            return;
        }
        // 再生か一時停止の間: 次のフレームから、選ぶまでゲームを一時的に止める（やめたら、続きから進む）
        // 待っていた切り替えは捨てる（編集中の確かめと同じ。残すと、その窓が無いのに途中のままになる）
        m_pendingAction = nullptr;
        m_isQuitPending = false;
        m_shouldOpenUnsavedConfirm = false;
        m_hasPlayBackup = check == EditorQuitCheck::WhilePlaying;
        m_isConfirmingPlayingQuit = true;
        m_shouldOpenPlayingQuitConfirm = true;
        m_hooks.m_setPlayHeld(true);
    }

    void SceneFileCommands::RequestSaveMaterialAsAsset(std::shared_ptr<Material> material) {
        if (material == nullptr || !m_store.IsWritable()) {
            return;
        }
        m_pendingMaterial = std::move(material);
        OpenNamePrompt(NamePurpose::SaveMaterial);
    }

    bool SceneFileCommands::SaveMaterialAsAsset(std::shared_ptr<Material> material, const std::string& name) {
        if (material == nullptr || !IsValidAssetName(name)) {
            return false;
        }
        const std::filesystem::path path = MakeMaterialAssetPath(name);
        // 書く前に、登録できるかを見る（使われている名前に書くと、次の普段の保存が古い物の値で書き戻す。R4・R5 の段 2）
        if (m_assets->CheckAdoptMaterialAsset(path, material) == AssetManager::MaterialAdoptCheck::UsedByAnother) {
            ENGINE_LOG_ERROR(std::format("failed: {} is used by another material now; the file was not changed. Choose another name.", PathToUtf8(path)));
            return false;
        }
        AssetFieldReferences references(*m_assets);
        if (!WriteAssetText(path, WriteJson(WriteMaterialAssetJson(*material, &references), JsonWriteStyle::Pretty))) {
            return false; // 前のファイルは残る（名前を 1 回替えて置き換える書き方）
        }
        if (!m_assets->AdoptMaterialAsset(path, material)) {
            // 書いた後に登録が失敗した。成功とは出さず、書いたファイルも表の古い物も残す（保存しない印は段 3）
            ENGINE_LOG_ERROR(std::format("failed: {} was written, but the material could not be registered as the asset.", PathToUtf8(path)));
            return false;
        }
        if (m_hooks.m_onMaterialSavedAsAsset) {
            m_hooks.m_onMaterialSavedAsAsset(path, material);
        }
        // 欄の参照が "#m<番号>" から資産のパスに替わるので、場面を変えた印を立てる
        m_hooks.m_setUnsavedEdits(true);
        ENGINE_LOG_INFO(std::format("Saved the material as the asset {}.", PathToUtf8(path)));
        return true;
    }

    void SceneFileCommands::RequestCreateSceneFile() {
        if (m_store.IsWritable()) {
            OpenNamePrompt(NamePurpose::CreateScene);
        }
    }

    SceneFileCommands::MaterialReloadResult SceneFileCommands::ReloadMaterialAsset(const std::shared_ptr<Material>& material) {
        const JsonValue reference = material != nullptr ? m_assets->FindAssetReference(AssetKind::Material, material.get()) : JsonValue();
        const std::optional<std::filesystem::path> path = reference.IsString() ? TryUtf8ToPath(reference.GetString()) : std::nullopt;
        if (!path) {
            ENGINE_LOG_WARN("The material was not reloaded because it is not a material asset.");
            return MaterialReloadResult::NotAsset;
        }
        if (!m_hooks.m_isStopped()) {
            ENGINE_LOG_WARN(std::format("The material asset {} was not reloaded because material assets are reloaded only while stopped.", PathToUtf8(*path)));
            return MaterialReloadResult::Failed;
        }
        // 戻せない Material（R5）は、Material の確かめで値を選ぶ（読み直しで印を外さない）
        if (const MaterialPlaySnapshot* const edits = FindMaterialEdits(); edits != nullptr && IsFailedMaterial(*edits, material)) {
            ENGINE_LOG_WARN(std::format("The material asset {} was not reloaded because it could not be restored. Choose its values first (File > Material check).", PathToUtf8(*path)));
            return MaterialReloadResult::Blocked;
        }
        const std::optional<std::string> text = m_store.TryReadText(*path);
        const std::optional<JsonValue> json = text ? TryParseJson(*text) : std::nullopt;
        if (!json) {
            ENGINE_LOG_WARN(std::format("The material asset {} was not reloaded because the file is missing or is not JSON. The values were not changed.", PathToUtf8(*path)));
            return MaterialReloadResult::Failed;
        }
        // 一度別の Material に読み（形の確かめは読み手と同じ）、できた物の値を入れる（途中まで入れない）
        AssetFieldReferences references(*m_assets);
        const std::shared_ptr<Material> loaded = ReadMaterialAssetJson(*json, references, PathToUtf8(*path));
        if (loaded == nullptr) {
            ENGINE_LOG_WARN(std::format("The material asset {} was not reloaded because the file could not be read as a material. The values were not changed.", PathToUtf8(*path)));
            return MaterialReloadResult::Failed;
        }
        if (!MaterialEditRecorder::ApplyValueText(*m_assets, *path, material, MaterialEditRecorder::MakeValueText(*m_assets, *loaded))) {
            return MaterialReloadResult::Failed;
        }
        ENGINE_LOG_INFO(std::format("Reloaded the material asset {} from its file.", PathToUtf8(*path)));
        if (m_hooks.m_refreshMaterialEdits) {
            m_hooks.m_refreshMaterialEdits(); // ファイルと同じになった物は、残した編集から外れる
        }
        return MaterialReloadResult::Reloaded;
    }

    bool SceneFileCommands::IsMaterialAssetBlocked(const std::shared_ptr<Material>& material) const {
        const MaterialPlaySnapshot* const edits = FindMaterialEdits();
        return material != nullptr && edits != nullptr && IsFailedMaterial(*edits, material);
    }

    void SceneFileCommands::RequestCreateMaterialFile() {
        if (CanCreateMaterialFile()) {
            OpenNamePrompt(NamePurpose::CreateMaterial);
        }
    }

    SceneFileCommands::MaterialCreateResult SceneFileCommands::CreateMaterialFile(const std::string& name) {
        if (!IsValidAssetName(name)) {
            return MaterialCreateResult::InvalidName;
        }
        const std::filesystem::path path = MakeMaterialAssetPath(name);
        if (!CanCreateMaterialFile()) {
            ENGINE_LOG_WARN(std::format("{} was not created: materials can be created only while stopped, with a writable asset folder.", PathToUtf8(path)));
            return MaterialCreateResult::Failed;
        }
        // 既定の Material を 1 つ作り、保存と同じ道で文字にする（標準の Pbr が引けなければ、ほかのシェーダーに替えずに止める）
        AssetFieldReferences references(*m_assets);
        JsonValue shaderReference = JsonValue::MakeObject();
        shaderReference.Set("standard", JsonValue(std::string_view(kNewMaterialShaderName)));
        const std::shared_ptr<const void> shader = references.ReadAssetReference(AssetKind::Shader, shaderReference);
        if (shader == nullptr) {
            ENGINE_LOG_ERROR(std::format("failed: {} was not created because the standard shader \"{}\" cannot be read.", PathToUtf8(path), kNewMaterialShaderName));
            return MaterialCreateResult::Failed;
        }
        const auto material = std::make_shared<Material>(std::const_pointer_cast<Shader>(std::static_pointer_cast<const Shader>(shader)), Vector4(1.0f, 1.0f, 1.0f, 1.0f));
        material->SetMetallic(kNewMaterialMetallic);
        material->SetRoughness(kNewMaterialRoughness);
        // 同じ名前は書き替えない（ファイルがある時と、ファイルは無いがその名前を生きている Material が使っている時）
        if (m_store.Exists(path) || m_assets->CheckAdoptMaterialAsset(path, material) == AssetManager::MaterialAdoptCheck::UsedByAnother) {
            ENGINE_LOG_WARN(std::format("{} was not created: a material with this name already exists. Choose another name.", PathToUtf8(path)));
            return MaterialCreateResult::Exists;
        }
        if (!WriteAssetText(path, WriteJson(WriteMaterialAssetJson(*material, &references), JsonWriteStyle::Pretty))) {
            return MaterialCreateResult::Failed;
        }
        ENGINE_LOG_INFO(std::format("Created the material {}.", PathToUtf8(path)));
        // 木で選ぶ（選ぶと、ファイルから読んだ物がインスペクターに出る。ここで作った物は手放す）
        if (m_hooks.m_selectProjectFile) {
            m_hooks.m_selectProjectFile(path);
        }
        return MaterialCreateResult::Created;
    }

    void SceneFileCommands::OpenNamePrompt(NamePurpose purpose) {
        m_namePurpose = purpose;
        m_shouldOpenNamePrompt = true;
        m_isOverwriteAsked = false;
        // 名前の付いたデータの Scene なら、その名前を初めの文字にする
        m_nameBuffer.clear();
        if (purpose == NamePurpose::SaveSceneAs) {
            if (const DataScene* dataScene = FindDataScene(m_hooks.m_sceneManager().FindCurrent()); dataScene != nullptr && !dataScene->GetPath().empty()) {
                std::string stem = WideToUtf8(dataScene->GetPath().filename().wstring());
                constexpr std::string_view kSuffix = ".scene.json";
                if (stem.ends_with(kSuffix)) {
                    stem.resize(stem.size() - kSuffix.size());
                }
                m_nameBuffer = stem;
            }
        }
    }

    std::string SceneFileCommands::MakeSceneStatusText(DebugLanguage language) const {
        const Scene* scene = m_hooks.m_sceneManager().FindCurrent();
        if (scene == nullptr) {
            return {};
        }
        std::string text;
        if (const auto* dataScene = dynamic_cast<const DataScene*>(scene); dataScene != nullptr && dataScene->GetKind() == DataSceneKind::Prefab) {
            text = std::format("{}{}", SelectDebugText(language, "プレハブ: ", "Prefab: "), WideToUtf8(dataScene->GetPath().filename().wstring()));
        }
        else if (dataScene != nullptr) {
            text = dataScene->GetPath().empty() ? std::string(SelectDebugText(language, "新しい Scene", "New scene")) : WideToUtf8(dataScene->GetPath().filename().wstring());
        }
        else {
            text = std::format("{}{}", GetSceneClassName(*scene), SelectDebugText(language, "（C++）", " (C++)"));
        }
        if (m_hooks.m_hasUnsavedEdits() && m_hooks.m_isStopped()) {
            text += " *";
        }
        return text;
    }

    void SceneFileCommands::CommitName(NamePurpose purpose, const std::string& name) {
        switch (purpose) {
        case NamePurpose::SaveSceneAs: {
            Scene* const scene = m_hooks.m_sceneManager().FindCurrent();
            if (scene == nullptr) {
                return;
            }
            const std::filesystem::path path = MakeScenePath(name);
            if (StopSaveForMaterials() || !WriteScene(*scene, path)) {
                return;
            }
            AddRecent(path);
            if (DataScene* dataScene = FindDataScene(scene)) {
                dataScene->SetPath(path); // データの Scene は開き直さない（細部 4）
            }
            else {
                OpenSceneFile(path); // C++ の場面は、書き出した Scene のファイルを開き直す（裏読みしてから切り替わる）
            }
            break;
        }
        case NamePurpose::CreateScene: {
            const std::filesystem::path path = MakeScenePath(name);
            if (WriteAssetText(path, MakeNewSceneText())) {
                ENGINE_LOG_INFO(std::format("Created the scene file {}.", PathToUtf8(path)));
                if (m_hooks.m_selectProjectFile) {
                    m_hooks.m_selectProjectFile(path);
                }
                RunAfterUnsavedCheck([this, path] { OpenSceneFile(path); });
            }
            break;
        }
        case NamePurpose::SaveMaterial: {
            std::shared_ptr<Material> material = std::move(m_pendingMaterial);
            if (material == nullptr) {
                return;
            }
            const std::string keptName = name; // name は m_nameBuffer を指すことがある（窓を開き直すと消える）
            if (!SaveMaterialAsAsset(material, keptName) &&
                m_assets->CheckAdoptMaterialAsset(MakeMaterialAssetPath(keptName), material) == AssetManager::MaterialAdoptCheck::UsedByAnother) {
                // 書く前に断った（窓で押せなくしているが、その後に変わった時）。名前を残して、窓を開き直す
                m_pendingMaterial = std::move(material);
                OpenNamePrompt(NamePurpose::SaveMaterial);
                m_nameBuffer = keptName;
            }
            break;
        }
        case NamePurpose::CreateMaterial:
            static_cast<void>(CreateMaterialFile(name)); // 断った理由はログに出る（窓では、同じ名前を押せなくしている）
            break;
        case NamePurpose::SavePrefab: {
            Scene* const scene = m_hooks.m_sceneManager().FindCurrent();
            GameObject* const root = scene != nullptr ? scene->Resolve(std::exchange(m_pendingPrefabObject, GameObjectHandle())) : nullptr;
            if (root == nullptr) {
                return;
            }
            const std::filesystem::path path = std::filesystem::path(L"Prefabs") / TryUtf8ToPath(name + ".prefab.json").value_or(std::filesystem::path());
            JsonValue json = WritePrefabJson(*root);
            if (!WriteAssetText(path, WriteJson(json, JsonWriteStyle::Pretty))) {
                return;
            }
            // 書いた物を覚え、物の木を置いた物に替える（値は替えない。子の ID は置いた物の ID の形になる）
            const std::shared_ptr<const PrefabAsset> asset = scene->GetServices().GetPrefabs().LoadFromJson(path, std::move(json));
            if (asset != nullptr && ConvertToPrefabInstance(*root, *asset)) {
                m_hooks.m_setUnsavedEdits(true);
                ENGINE_LOG_INFO(std::format("Saved {} as the prefab {}.", root->GetName(), PathToUtf8(path)));
            }
            break;
        }
        case NamePurpose::None:
            break;
        }
    }

    void SceneFileCommands::RequestSaveAsPrefab(GameObjectHandle object) {
        if (!m_store.IsWritable() || !m_hooks.m_isStopped()) {
            return;
        }
        m_pendingPrefabObject = object;
        OpenNamePrompt(NamePurpose::SavePrefab);
    }

    void SceneFileCommands::OpenPrefabForEdit(const std::filesystem::path& prefabPath) {
        RunAfterUnsavedCheck([this, prefabPath] {
            std::optional<JsonValue> json = ReadSceneFile(*m_assets, prefabPath);
            if (!json) {
                return; // Error は ReadSceneFile が出してある
            }
            // 戻る先は、開く前の場面の写し（データの Scene は今の値の JSON。置いた物は戻ったときに新しいプレハブから作る。プレハブの編集の場面からは取り直さない）
            if (const Scene* current = m_hooks.m_sceneManager().FindCurrent(); current != nullptr && !IsEditingPrefab()) {
                m_returnScene = current->CreateFreshCopy();
            }
            m_hooks.m_sceneManager().Request(std::make_unique<DataScene>(prefabPath, std::move(json), DataSceneKind::Prefab));
        });
    }

    void SceneFileCommands::ReturnFromPrefab() {
        if (m_returnScene == nullptr) {
            return;
        }
        RunAfterUnsavedCheck([this] {
            if (m_returnScene != nullptr) {
                m_hooks.m_sceneManager().Request(std::move(m_returnScene));
            }
        });
    }

    GameObject* SceneFileCommands::PlacePrefab(const std::string& prefabPath, const Vector3* position) {
        Scene* const scene = m_hooks.m_sceneManager().FindCurrent();
        const std::optional<std::filesystem::path> path = TryUtf8ToPath(prefabPath);
        if (scene == nullptr || !path || !m_hooks.m_isStopped()) {
            return nullptr;
        }
        GameObject* root = scene->Instantiate(*path);
        if (root != nullptr) {
            if (position != nullptr) {
                root->GetTransform().SetLocalPosition(*position);
            }
            m_hooks.m_setUnsavedEdits(true);
        }
        return root;
    }

    std::string SceneFileCommands::MakeStatusButtonLabel(DebugLanguage language) const {
        return IsEditingPrefab() && m_returnScene != nullptr ? std::string(SelectDebugText(language, "Scene に戻る###Back to scene", "Back to scene")) : std::string();
    }

    void SceneFileCommands::Show() {
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        ShowNamePrompt(language);
        ShowUnsavedConfirm(language);
        ShowPlayingQuitConfirm(language);
        UpdateSaveAndQuit();
        TrackKeptEdits();
        ShowKeptEditsWindow(language);
        ShowMaterialBlockedNotice(language);
        ShowSaveQuitResult(language);
    }

    void SceneFileCommands::ShowNamePrompt(DebugLanguage language) {
        if (m_shouldOpenNamePrompt) {
            ImGui::OpenPopup(kNamePromptId);
            m_shouldOpenNamePrompt = false;
        }
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        const char* title = m_namePurpose == NamePurpose::SavePrefab   ? SelectDebugText(language, "プレハブとして保存###SceneFileNamePrompt", "Save as prefab###SceneFileNamePrompt")
                          : m_namePurpose == NamePurpose::SaveMaterial ? SelectDebugText(language, "Material を資産として保存###SceneFileNamePrompt", "Save material as asset###SceneFileNamePrompt")
                          : m_namePurpose == NamePurpose::CreateScene ? SelectDebugText(language, "Scene を作る###SceneFileNamePrompt", "Create scene###SceneFileNamePrompt")
                          : m_namePurpose == NamePurpose::CreateMaterial ? SelectDebugText(language, "Material を作る###SceneFileNamePrompt", "Create material###SceneFileNamePrompt")
                                                                       : SelectDebugText(language, "名前を付けて保存###SceneFileNamePrompt", "Save as###SceneFileNamePrompt");
        if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (m_namePurpose != NamePurpose::None && !ImGui::IsPopupOpen(kNamePromptId) && !m_shouldOpenNamePrompt) {
                m_namePurpose = NamePurpose::None; // ほかの物が閉じた
                m_pendingMaterial.reset();
            }
            return;
        }
        const bool isMaterial = m_namePurpose == NamePurpose::SaveMaterial;
        const bool isNewMaterial = m_namePurpose == NamePurpose::CreateMaterial;
        const bool isCreate = isNewMaterial || m_namePurpose == NamePurpose::CreateScene;
        const bool isPrefab = m_namePurpose == NamePurpose::SavePrefab;
        ImGui::TextUnformatted(isPrefab ? "Assets/Prefabs/<name>.prefab.json" : isMaterial || isNewMaterial ? "Assets/Materials/<name>.material.json" : "Assets/Scenes/<name>.scene.json");
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        char buffer[kMaxAssetNameLength + 1] = {};
        m_nameBuffer.copy(buffer, std::min(m_nameBuffer.size(), kMaxAssetNameLength));
        if (ImGui::InputText(SelectDebugText(language, "名前###Name", "Name"), buffer, sizeof(buffer))) {
            m_nameBuffer = buffer;
            m_isOverwriteAsked = false;
        }
        const bool isValid = IsValidAssetName(m_nameBuffer);
        if (!isValid) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "英数字と _ と - だけ（64 文字まで）", "Letters, digits, _ and - only (up to 64)"));
        }
        const std::filesystem::path path = !isValid ? std::filesystem::path()
                                         : isPrefab   ? std::filesystem::path(L"Prefabs") / TryUtf8ToPath(m_nameBuffer + ".prefab.json").value_or(std::filesystem::path())
                                         : isMaterial || isNewMaterial ? MakeMaterialAssetPath(m_nameBuffer)
                                                      : MakeScenePath(m_nameBuffer);
        const bool exists = isValid && m_store.Exists(path);
        // 使われている Material の名前には保存できない（書く前に断る。R4・R5 の段 2。ユーザーの答え 3 の A）
        const bool isUsedByAnother = isValid && isMaterial &&
            m_assets->CheckAdoptMaterialAsset(path, m_pendingMaterial) == AssetManager::MaterialAdoptCheck::UsedByAnother;
        if (isUsedByAnother) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
            ImGui::TextUnformatted(std::format("{}{}", m_nameBuffer,
                SelectDebugText(language, " は今使われている Material なので、この名前には保存できない。別の名前にするか、やめる。",
                    " is used by a material now, so it cannot be saved with this name. Choose another name or cancel.")).c_str());
            ImGui::PopTextWrapPos();
        }
        // 新しい Material は、同じ名前を上書きしない（押せなくする。ファイルは無いが、その名前を生きている Material が使っている時も。作った物の名前の C3）
        const bool isNewMaterialTaken = isValid && isNewMaterial && (exists || IsLiveMaterialAssetPath(*m_assets, path));
        if (isNewMaterialTaken) {
            ImGui::TextUnformatted(SelectDebugText(language, "同じ名前の Material がある。別の名前にする。", "A material with this name exists. Choose another name."));
        }
        if (m_isOverwriteAsked) {
            ImGui::TextUnformatted(SelectDebugText(language, "同じ名前のファイルがある。上書きしますか。", "A file with this name exists. Overwrite?"));
        }
        const bool canCommit = isValid && !isUsedByAnother && !isNewMaterialTaken;
        ImGui::BeginDisabled(!canCommit);
        const bool isOkPressed = ImGui::Button(m_isOverwriteAsked ? SelectDebugText(language, "上書きする###OK", "Overwrite###OK")
                                               : isCreate         ? SelectDebugText(language, "作る（Enter）###OK", "Create (Enter)###OK")
                                                                  : SelectDebugText(language, "保存する（Enter）###OK", "Save (Enter)###OK")) ||
            (canCommit && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)));
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool isCancelPressed = ImGui::Button(SelectDebugText(language, "やめる（Esc）###Cancel", "Cancel (Esc)###Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (isOkPressed && canCommit) {
            if (exists && !m_isOverwriteAsked) {
                m_isOverwriteAsked = true;
            }
            else {
                const NamePurpose purpose = m_namePurpose;
                m_namePurpose = NamePurpose::None;
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                CommitName(purpose, m_nameBuffer);
                return;
            }
        }
        if (isCancelPressed) {
            m_namePurpose = NamePurpose::None;
            m_pendingMaterial.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void SceneFileCommands::ShowUnsavedConfirm(DebugLanguage language) {
        if (m_shouldOpenUnsavedConfirm) {
            ImGui::OpenPopup(kUnsavedConfirmId);
            m_shouldOpenUnsavedConfirm = false;
        }
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (!ImGui::BeginPopupModal(SelectDebugText(language, "保存していない変更###SceneFileUnsavedConfirm", "Unsaved changes###SceneFileUnsavedConfirm"), nullptr,
                ImGuiWindowFlags_AlwaysAutoResize)) {
            // 終わる前の確かめは、選ぶ前にほかの窓などで閉じられたら、出し直す（確かめの間の終わる頼みは捨てるので、もう一度頼んでも出ないため）
            // 切り替える前の確かめは、閉じられたら待っていた切り替えを捨てる（窓が無いのに、再生の操作などを止めたままにしない）
            if (m_pendingAction && !ImGui::IsPopupOpen(kUnsavedConfirmId)) {
                if (m_isQuitPending) {
                    m_shouldOpenUnsavedConfirm = true;
                }
                else {
                    ENGINE_LOG_INFO("The confirmation was closed by another window. Switching the scene was canceled, the same as choosing Cancel.");
                    m_pendingAction = nullptr;
                }
            }
            return;
        }
        if (!m_pendingAction) {
            // 再生中の確かめに替わったフレーム。ボタンと Esc が、そちらの確かめに効かないように、閉じるだけ
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * kConfirmWrapInFonts);
        ImGui::TextUnformatted(m_isQuitPending && m_isQuitUndecided
                                   ? SelectDebugText(language, "変更が残っているかを確かめられなかった。保存しないで終わると、今の場面の変更を失うおそれがある。",
                                         "Could not check for unsaved changes. If you quit without saving, changes to the current scene may be lost.")
                               : m_isQuitPending && m_quitHasSceneEdits
                                   ? SelectDebugText(language, "今の場面に保存していない変更がある。終わる前に保存しますか。", "The current scene has unsaved changes. Save before quitting?")
                               : m_isQuitPending ? SelectDebugText(language, "保存していない Material がある。終わる前に保存しますか。", "Some materials have unsaved changes. Save before quitting?")
                               : !m_hooks.m_hasUnsavedEdits() && !m_pendingMaterialEditPaths.empty()
                                   ? SelectDebugText(language, "今の場面が使う Material に、保存していない編集がある。切り替える前に保存しますか。",
                                         "Materials used by the current scene have unsaved edits. Save before switching?")
                                   : SelectDebugText(language, "今の場面に保存していない変更がある。切り替える前に保存しますか。", "The current scene has unsaved changes. Save before switching?"));
        const bool hasMaterialEdits = !m_isQuitPending && !m_pendingMaterialEditPaths.empty();
        if (hasMaterialEdits) {
            ImGui::TextUnformatted(std::format("{}{}", SelectDebugText(language, "保存していない編集のある Material: ", "Materials with unsaved edits: "),
                JoinMaterialNames(m_pendingMaterialEditPaths, language)).c_str());
        }
        if (m_isQuitPending) {
            ShowQuitMaterialLines(language);
        }
        // 終わる時は「保存して終わる」の順番で書く（C++ の場面でも、Material だけの変更なら書ける。R6）
        const bool canSave = m_isQuitPending ? CanSaveForQuit() : CanSaveCurrentScene();
        if (!canSave) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "（C++ の場面と名前の無い場面は、ここでは保存できない。名前を付けて保存を使う）", "(C++ scenes and unnamed scenes cannot be saved here. Use Save as)"));
        }
        else if (m_isQuitPending && !CanSaveCurrentScene()) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "（この場面は保存しない。Material だけを書いて終わる）", "(This scene is not saved. Only the materials are written before quitting)"));
        }
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        ImGui::BeginDisabled(!canSave);
        const bool isSavePressed = ImGui::Button(m_isQuitPending ? SelectDebugText(language, "保存して終わる###Save", "Save and quit###Save") : SelectDebugText(language, "保存して切り替える###Save", "Save and switch###Save"));
        ImGui::EndDisabled();
        ImGui::SameLine();
        // Material の編集がある切り替えは、「保存しない」を 2 つにする（一覧に残す・一緒に捨てる。段 1b）
        bool isDiscardPressed = false;
        bool isDiscardMaterialsPressed = false;
        if (hasMaterialEdits) {
            isDiscardPressed = ImGui::Button(SelectDebugText(language, "保存しないで切り替える（Material の編集は一覧に残す）###Discard",
                "Switch without saving (keep material edits in the list)###Discard"));
            ImGui::SameLine();
            isDiscardMaterialsPressed = ImGui::Button(SelectDebugText(language, "保存しないで切り替える（Material の編集も捨てる）###DiscardMaterials",
                "Switch without saving (discard material edits)###DiscardMaterials"));
        }
        else {
            isDiscardPressed = ImGui::Button(m_isQuitPending ? SelectDebugText(language, "保存しないで終わる###Discard", "Quit without saving###Discard")
                                                             : SelectDebugText(language, "保存しないで切り替える###Discard", "Switch without saving###Discard"));
        }
        ImGui::SameLine();
        const bool isCancelPressed = ImGui::Button(SelectDebugText(language, "やめる（Esc）###Cancel", "Cancel (Esc)###Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        // 保存できた後も、保存しないときと同じく、待っていた物を行う
        const bool shouldContinue = ((isSavePressed && canSave && (m_isQuitPending ? SaveForQuit() : SaveCurrentScene())) || isDiscardPressed || isDiscardMaterialsPressed) && m_pendingAction;
        if (shouldContinue || isCancelPressed) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        if (shouldContinue) {
            ContinueWithoutSaving(isDiscardMaterialsPressed ? MaterialEditChoice::Discard : MaterialEditChoice::Keep);
        }
        else if (isCancelPressed) {
            CancelConfirm();
        }
    }

    void SceneFileCommands::ShowFailures(DebugLanguage language, MaterialPlaySnapshot& edits, bool isStopped) {
        using Reason = MaterialPlaySnapshot::FailureReason;
        using Choice = MaterialPlaySnapshot::ResolveChoice;
        const std::vector<MaterialPlaySnapshot::Failure>& failures = edits.GetFailures();
        if (failures.empty()) {
            return;
        }
        ImGui::SeparatorText(SelectDebugText(language, "戻せない Material", "Materials that could not be restored"));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(SelectDebugText(language,
            "再生を止めた時に、再生の前の値に戻せなかった Material。値を選ぶまで、どの値にも自動では替えない。場面で使う物がある間は、場面を保存できない。",
            "Materials that could not be restored to their values from before play. They are not changed until you choose their values. Scenes cannot be saved while one is in use."));
        ImGui::PopTextWrapPos();
        for (std::size_t i = 0; i < failures.size() && i < m_failureChoices.size(); ++i) {
            const MaterialPlaySnapshot::Failure& failure = failures[i];
            ImGui::PushID(static_cast<int>(1000 + i));
            ImGui::Separator();
            ImGui::TextUnformatted(PathToUtf8(failure.m_path).c_str());
            const char* reason = "";
            switch (failure.m_reason) {
            case Reason::NoSnapshot:
                reason = SelectDebugText(language, "再生の前の値の写しが無い", "No values from before play");
                break;
            case Reason::ObjectMoved:
                reason = SelectDebugText(language, "再生の前の物が別の所で生きている（この名前の物だけを選ぶ）", "The material from before play is alive elsewhere (only this name is changed)");
                break;
            case Reason::CannotRebuild:
            case Reason::Mismatch:
                reason = SelectDebugText(language, "再生の前の値を作り直せなかった", "The values from before play could not be rebuilt");
                break;
            case Reason::SavedDuringPlay:
                reason = SelectDebugText(language, "再生中に別の値を保存した", "Different values were saved during play");
                break;
            case Reason::FileChangedDuringPlay:
                reason = SelectDebugText(language, "再生中にファイルが変わったおそれ", "The file may have changed during play");
                break;
            case Reason::FileChangedOutside:
                reason = SelectDebugText(language, "再生の間に外でファイルが変わった・消えた・壊れた（か、元と写しが違った）",
                    "The file was changed, removed, or broken outside during play (or the source and the copy differ)");
                break;
            }
            ImGui::TextDisabled("%s%s", reason, edits.IsFailureInUse(i) ? "" : SelectDebugText(language, "（今使う場面は無い。選んだ値は「保存していない Material」に移る）",
                                                                                  " (no scene uses it now; the chosen values move to Unsaved materials)"));
            if (std::ranges::find(m_failureChoices[i], static_cast<std::uint8_t>(Choice::File)) == m_failureChoices[i].end()) {
                ImGui::TextDisabled("%s", SelectDebugText(language, "ファイルが無いか読めない。値を選んで保存すると、ファイルを作り直す。",
                                               "The file is missing or unreadable. Choosing values and saving writes the file again."));
            }
            bool isChanged = false;
            ImGui::BeginDisabled(!isStopped);
            for (const std::uint8_t value : m_failureChoices[i]) {
                const auto choice = static_cast<Choice>(value);
                const char* label = "";
                switch (choice) {
                case Choice::PlayStart:
                    label = failure.m_reason == Reason::FileChangedDuringPlay ? SelectDebugText(language, "最初に読んだ値###PlayStart", "First read values###PlayStart")
                                                                               : SelectDebugText(language, "再生の前の値###PlayStart", "Values before play###PlayStart");
                    break;
                case Choice::SavedDuringPlay:
                    label = SelectDebugText(language, "再生中に保存した値###Saved", "Values saved during play###Saved");
                    break;
                case Choice::Current:
                    label = SelectDebugText(language, "今の値###Current", "Current values###Current");
                    break;
                case Choice::File:
                    label = SelectDebugText(language, "ファイルの値###File", "File values###File");
                    break;
                }
                ImGui::SameLine();
                if (ImGui::Button(label)) {
                    const std::string name = PathToUtf8(failure.m_path);
                    switch (edits.ResolveFailure(i, choice)) {
                    case MaterialPlaySnapshot::ResolveResult::Resolved:
                        m_hooks.m_setUnsavedEdits(true); // 値が変わったかもしれない（保存すると書かれる）
                        m_failureMessage = name + SelectDebugText(language, ": 値を選んだ。", ": values chosen.");
                        break;
                    case MaterialPlaySnapshot::ResolveResult::MovedToKeptEdits:
                        m_failureMessage = name + SelectDebugText(language, ": 選んだ値を「保存していない Material」に移した。", ": the chosen values moved to Unsaved materials.");
                        break;
                    case MaterialPlaySnapshot::ResolveResult::CannotApply:
                        m_failureMessage = name + SelectDebugText(language, ": 入れた値が合わなかったので、元に戻した。", ": the values did not match, so nothing was changed.");
                        break;
                    case MaterialPlaySnapshot::ResolveResult::NotOffered:
                        m_failureMessage = name + SelectDebugText(language, ": 今は選べない。調べ直してください。", ": not available now. Check again.");
                        break;
                    }
                    isChanged = true;
                    break; // failure は消えたかもしれないので、もう触らない
                }
            }
            ImGui::EndDisabled();
            ImGui::PopID();
            if (isChanged) {
                m_shouldRecheckKeptEdits = true;
                break; // 一覧が変わったので、次のフレームに描き直す
            }
        }
        if (!m_failureMessage.empty()) {
            ImGui::TextWrapped("%s", m_failureMessage.c_str());
        }
    }

    void SceneFileCommands::ShowMaterialBlockedNotice(DebugLanguage language) {
        if (m_shouldOpenMaterialBlocked) {
            ImGui::OpenPopup(kMaterialBlockedId);
            m_shouldOpenMaterialBlocked = false;
        }
        if (!ImGui::BeginPopupModal(SelectDebugText(language, "保存できない###SceneFileMaterialBlocked", "Cannot save###SceneFileMaterialBlocked"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        ImGui::TextUnformatted(SelectDebugText(language, "場面が使う Material か、インスペクターの Material に、戻せなかった物がある。先に値を選んでください。",
            "Some materials used by the scene or shown in the Inspector could not be restored. Choose their values first."));
        if (ImGui::Button(SelectDebugText(language, "選ぶ窓を開く###Open", "Open the window###Open"))) {
            OpenKeptEditsWindow();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(SelectDebugText(language, "やめる（Esc）###Cancel", "Cancel (Esc)###Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void SceneFileCommands::ShowKeptEditsWindow(DebugLanguage language) {
        MaterialPlaySnapshot* const edits = FindMaterialEdits();
        if (edits == nullptr || !m_isKeptEditsWindowOpen) {
            return;
        }
        const std::vector<MaterialPlaySnapshot::KeptEdit>& kept = edits->GetKeptEdits();
        if (m_shouldRecheckKeptEdits || m_keptEditSourceStates.size() != kept.size()) {
            // 元のファイルは、開いた時・調べ直す時・一覧が変わった時だけ読む（毎フレームは読まない）
            m_keptEditSourceStates.clear();
            for (std::size_t i = 0; i < kept.size(); ++i) {
                m_keptEditSourceStates.push_back(static_cast<std::uint8_t>(edits->CheckKeptEditSource(i)));
            }
            m_shouldRecheckKeptEdits = false;
        }
        const float fontSize = ImGui::GetFontSize();
        ImGui::SetNextWindowSize(ImVec2(fontSize * 36.0f, fontSize * 16.0f), ImGuiCond_FirstUseEver);
        if (!ImGui::Begin(SelectDebugText(language, "Material の確かめ###SceneFileKeptEdits", "Material check###SceneFileKeptEdits"), &m_isKeptEditsWindowOpen)) {
            ImGui::End();
            return;
        }
        const bool isStopped = m_hooks.m_isStopped();
        if (m_shouldRecheckKeptEdits || m_failureChoices.size() != edits->GetFailures().size()) {
            // 選べる値は、開いた時・調べ直す時・一覧が変わった時だけ調べる（写しを作り直し、ファイルを読むため）
            m_failureChoices.clear();
            for (std::size_t i = 0; i < edits->GetFailures().size(); ++i) {
                std::vector<std::uint8_t> choices;
                for (const MaterialPlaySnapshot::ResolveChoice choice : edits->GetResolveChoices(i)) {
                    choices.push_back(static_cast<std::uint8_t>(choice));
                }
                m_failureChoices.push_back(std::move(choices));
            }
        }
        ShowFailures(language, *edits, isStopped);
        ImGui::SeparatorText(SelectDebugText(language, "保存していない Material", "Unsaved materials"));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(SelectDebugText(language,
            "使う場面が無くなった Material の、保存していない編集。普段の保存では書かれず、エディターを閉じると消える。使うには、その Material を使う場面を開いて「使う」を押し、保存する。",
            "Unsaved edits of materials that no scene uses now. Saving does not write them, and they are lost when the editor closes. To use one, open a scene that uses the material, press Use, and save."));
        ImGui::PopTextWrapPos();
        if (ImGui::Button(SelectDebugText(language, "調べ直す###Recheck", "Check again###Recheck"))) {
            m_shouldRecheckKeptEdits = true;
        }
        bool hasAny = false;
        for (std::size_t i = 0; i < kept.size() && i < m_keptEditSourceStates.size(); ++i) {
            if (!MaterialPlaySnapshot::IsDetached(kept[i])) {
                continue;
            }
            hasAny = true;
            ImGui::PushID(static_cast<int>(i));
            ImGui::Separator();
            ImGui::TextUnformatted(PathToUtf8(kept[i].m_entry.m_path).c_str());
            const auto state = static_cast<MaterialPlaySnapshot::KeptSourceState>(m_keptEditSourceStates[i]);
            ImGui::TextDisabled("%s", state == MaterialPlaySnapshot::KeptSourceState::Same ? SelectDebugText(language, "ファイルは写しの時と同じ", "The file is the same as when the edit was kept")
                                     : state == MaterialPlaySnapshot::KeptSourceState::Changed
                                         ? SelectDebugText(language, "ファイルが変わった（使えない）", "The file changed (cannot be used)")
                                         : SelectDebugText(language, "ファイルが無いか、読めない（使えない）", "The file is missing or unreadable (cannot be used)"));
            const bool isInUse = edits->IsKeptEditInUse(i);
            bool isChanged = false;
            ImGui::BeginDisabled(!isStopped || !isInUse || state != MaterialPlaySnapshot::KeptSourceState::Same);
            if (ImGui::Button(SelectDebugText(language, "使う###Use", "Use###Use"))) {
                const MaterialPlaySnapshot::ApplyResult result = edits->ApplyKeptEdit(i);
                const std::string name = PathToUtf8(kept[i].m_entry.m_path);
                switch (result) {
                case MaterialPlaySnapshot::ApplyResult::Applied:
                    m_hooks.m_setUnsavedEdits(true); // 場面の Material の値が変わった（保存すると書かれる）
                    m_keptEditMessage = std::format("{}{}", name, SelectDebugText(language, ": 使った。場面に未保存の印を付けた。", ": used. The scene is marked as unsaved."));
                    break;
                case MaterialPlaySnapshot::ApplyResult::SourceChanged:
                    m_keptEditMessage = std::format("{}{}", name, SelectDebugText(language, ": ファイルが変わったので使わなかった。", ": not used because the file changed."));
                    break;
                case MaterialPlaySnapshot::ApplyResult::CannotRebuild:
                    m_keptEditMessage = std::format("{}{}", name, SelectDebugText(language, ": 写しから値を作れないので使わなかった。", ": not used because the values could not be rebuilt."));
                    break;
                default:
                    m_keptEditMessage = std::format("{}{}", name, SelectDebugText(language, ": 使う物が無いので使わなかった。", ": not used because nothing uses it."));
                    break;
                }
                isChanged = true;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!isStopped);
            if (ImGui::Button(SelectDebugText(language, "捨てる###Discard", "Discard###Discard"))) {
                m_discardKeptEditIndex = i;
                m_shouldOpenKeptEditDiscard = true;
            }
            ImGui::EndDisabled();
            if (!isInUse) {
                ImGui::TextDisabled("%s", SelectDebugText(language, "この Material を使う場面を開くと使えます", "Open a scene that uses this material to use it"));
            }
            ImGui::PopID();
            if (isChanged) {
                m_shouldRecheckKeptEdits = true;
                break; // 一覧が変わったので、次のフレームに描き直す
            }
        }
        if (!hasAny) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "（無し）", "(none)"));
        }
        if (!m_keptEditMessage.empty()) {
            ImGui::Separator();
            ImGui::TextWrapped("%s", m_keptEditMessage.c_str());
        }
        // 捨てる前の確かめ
        if (m_shouldOpenKeptEditDiscard) {
            ImGui::OpenPopup(kKeptEditDiscardId);
            m_shouldOpenKeptEditDiscard = false;
        }
        if (ImGui::BeginPopupModal(SelectDebugText(language, "編集を捨てる###SceneFileKeptEditDiscard", "Discard edit###SceneFileKeptEditDiscard"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            const bool isValid = m_discardKeptEditIndex < kept.size() && MaterialPlaySnapshot::IsDetached(kept[m_discardKeptEditIndex]);
            if (isValid) {
                ImGui::TextUnformatted(std::format("{}{}", PathToUtf8(kept[m_discardKeptEditIndex].m_entry.m_path),
                    SelectDebugText(language, " の編集を捨てます。元に戻せません。", ": discard this edit? This cannot be undone.")).c_str());
            }
            const bool isDiscard = ImGui::Button(SelectDebugText(language, "捨てる###DiscardYes", "Discard###DiscardYes"));
            ImGui::SameLine();
            const bool isCancel = ImGui::Button(SelectDebugText(language, "やめる（Esc）###DiscardNo", "Cancel (Esc)###DiscardNo")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
            if (isDiscard && isValid && isStopped) {
                edits->DiscardKeptEdit(m_discardKeptEditIndex);
                m_keptEditMessage.clear();
                m_shouldRecheckKeptEdits = true;
            }
            if (isDiscard || isCancel || !isValid) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::End();
    }

    bool SceneFileCommands::CanSaveForQuit() const {
        // C++ の場面と名前の無い場面は、場面の変更が無ければ（Material だけの変更なら）書ける（R6 の答え ①）
        return m_hooks.m_isStopped() && m_store.IsWritable() && (CanSaveCurrentScene() || (!m_quitHasSceneEdits && !m_hooks.m_hasUnsavedEdits()));
    }

    bool SceneFileCommands::SaveForQuit() {
        // 「保存して終わる」だけの順番: 全部確かめる → Material → 場面（普通の保存の順番は変えない。R6）
        Scene* const scene = m_hooks.m_sceneManager().FindCurrent();
        if (scene == nullptr || !m_hooks.m_isStopped() || !m_store.IsWritable()) {
            return false;
        }
        if (StopSaveForMaterials()) {
            return false; // 戻せない物の値を選ぶまで、何も書かない
        }
        const bool shouldWriteScene = CanSaveCurrentScene();
        if (!shouldWriteScene && m_hooks.m_hasUnsavedEdits()) {
            ENGINE_LOG_WARN("Nothing was saved because this scene cannot be saved here (C++ scenes and unnamed scenes). Use Save as.");
            return false;
        }
        const DataScene* const dataScene = FindDataScene(scene);
        const std::string sceneName = dataScene != nullptr ? PathToUtf8(dataScene->GetPath()) : std::string();
        SaveQuitResult result;
        const std::vector<std::pair<std::filesystem::path, std::string>> changed = CollectChangedMaterialTexts();
        for (std::size_t i = 0; i < changed.size(); ++i) {
            if (!WriteAssetText(changed[i].first, changed[i].second)) {
                // 書けない物で止め、残りは書かない（先に書けた物は戻さない）
                result.m_failed.push_back(PathToUtf8(changed[i].first));
                for (std::size_t j = i + 1; j < changed.size(); ++j) {
                    result.m_pending.push_back(PathToUtf8(changed[j].first));
                }
                if (shouldWriteScene) {
                    result.m_pending.push_back(sceneName);
                }
                return StopSaveAndQuit(std::move(result));
            }
            ENGINE_LOG_INFO(std::format("Saved the material asset {}.", PathToUtf8(changed[i].first)));
            result.m_written.push_back(PathToUtf8(changed[i].first));
        }
        if (shouldWriteScene) {
            // Material は書いた後なので、普通の保存の中の Material の書き込みは、何も書かない
            if (!SaveCurrentScene()) {
                result.m_failed.push_back(sceneName);
                return StopSaveAndQuit(std::move(result));
            }
        }
        else if (m_hooks.m_refreshMaterialEdits) {
            m_hooks.m_refreshMaterialEdits(); // C++ の場面: Material だけを書いた。書けた物は、残した編集から外れる
        }
        return true;
    }

    bool SceneFileCommands::StopSaveAndQuit(SaveQuitResult result) {
        ENGINE_LOG_WARN(std::format("Did not quit because {} file(s) could not be written ({} written, {} not written yet). Files already written are not rolled back.",
            result.m_failed.size(), result.m_written.size(), result.m_pending.size()));
        m_saveQuitResult = std::move(result);
        m_shouldOpenSaveQuitResult = true;
        return false;
    }

    void SceneFileCommands::SaveAndQuitAfterStop() {
        // 確かめの間の止めを外して再生を止める。戻し終えたフレームの UpdateSaveAndQuit で書く
        m_isConfirmingPlayingQuit = false;
        m_isSaveQuitAfterStop = true;
        m_saveQuitWaitFrames = 0;
        m_hooks.m_setPlayHeld(false);
        if (m_hooks.m_requestStop) {
            m_hooks.m_requestStop();
        }
        ENGINE_LOG_INFO("Stopping play to save before quitting.");
    }

    void SceneFileCommands::UpdateSaveAndQuit() {
        if (!m_isSaveQuitAfterStop) {
            return;
        }
        const bool isSettled = m_hooks.m_isStopSettled ? m_hooks.m_isStopSettled() : m_hooks.m_isStopped();
        if (!isSettled) {
            if (++m_saveQuitWaitFrames > kMaxSaveQuitWaitFrames) {
                m_isSaveQuitAfterStop = false;
                ENGINE_LOG_WARN("Did not save or quit because stopping play did not finish. Choose Save and quit again.");
            }
            return;
        }
        m_isSaveQuitAfterStop = false;
        if (SaveForQuit()) {
            m_hooks.m_quit();
        }
    }

    void SceneFileCommands::ShowSaveQuitResult(DebugLanguage language) {
        if (m_shouldOpenSaveQuitResult) {
            ImGui::OpenPopup(kSaveQuitResultId);
            m_shouldOpenSaveQuitResult = false;
        }
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (!ImGui::BeginPopupModal(SelectDebugText(language, "保存して終わる（途中で止めた）###SceneFileSaveQuitResult", "Save and quit (stopped)###SceneFileSaveQuitResult"), nullptr,
                ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * kConfirmWrapInFonts);
        ImGui::TextUnformatted(SelectDebugText(language, "書けない物があったので、終わらなかった。先に書けた物は、そのまま残る（元に戻さない）。",
            "Some files could not be written, so the editor did not quit. Files already written stay as they are (they are not rolled back)."));
        const auto showList = [language](const char* japanese, const char* english, const std::vector<std::string>& names) {
            if (names.empty()) {
                return;
            }
            std::string text;
            for (const std::string& name : names) {
                text += (text.empty() ? "" : SelectDebugText(language, "、", ", ")) + name;
            }
            ImGui::TextUnformatted(std::format("{}{}", SelectDebugText(language, japanese, english), text).c_str());
        };
        showList("書けた: ", "Written: ", m_saveQuitResult.m_written);
        showList("書けない: ", "Failed: ", m_saveQuitResult.m_failed);
        showList("まだ書いていない: ", "Not written yet: ", m_saveQuitResult.m_pending);
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (ImGui::Button(SelectDebugText(language, "閉じる（Esc）###Close", "Close (Esc)###Close")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void SceneFileCommands::ShowQuitMaterialLines(DebugLanguage language) const {
        if (!m_quitMaterials.m_unsavedPaths.empty()) {
            ImGui::TextUnformatted(std::format("{}{}", SelectDebugText(language, "保存していない Material: ", "Materials with unsaved changes: "),
                JoinMaterialNames(m_quitMaterials.m_unsavedPaths, language)).c_str());
        }
        if (m_quitMaterials.m_keptEditCount > 0 || m_quitMaterials.m_failureCount > 0) {
            const std::size_t kept = m_quitMaterials.m_keptEditCount;
            const std::size_t failures = m_quitMaterials.m_failureCount;
            ImGui::TextUnformatted(std::vformat(SelectDebugText(language,
                "一覧に残した編集 {} 件と、戻せない Material {} 件は、終わると失われる（ファイル > Material の確かめ）。",
                "{} kept edits and {} materials that could not be restored will be lost when you quit (File > Material check)."),
                std::make_format_args(kept, failures)).c_str());
        }
    }

    void SceneFileCommands::ShowPlayingQuitConfirm(DebugLanguage language) {
        constexpr const char* kPopupId = "###ScenePlayingQuitConfirm";
        if (m_shouldOpenPlayingQuitConfirm) {
            ImGui::OpenPopup(kPopupId);
            m_shouldOpenPlayingQuitConfirm = false;
        }
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (!ImGui::BeginPopupModal(SelectDebugText(language, "保存していない変更###ScenePlayingQuitConfirm", "Unsaved changes###ScenePlayingQuitConfirm"), nullptr,
                ImGuiWindowFlags_AlwaysAutoResize)) {
            // 選ぶ前にほかの窓などで閉じられたら、出し直す（再生を止めたままにしない）
            m_shouldOpenPlayingQuitConfirm = m_isConfirmingPlayingQuit;
            return;
        }
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * kConfirmWrapInFonts);
        // 場面か Material の変更の文（Material の名前と、終わると失われる物の行は、下の ShowQuitMaterialLines。R7）
        ImGui::TextUnformatted(m_isQuitUndecided
                                   ? SelectDebugText(language, "変更が残っているかを確かめられなかった。保存しないで終わると、再生の前の変更を失うおそれがある。",
                                         "Could not check for unsaved changes. If you quit without saving, changes made before playing may be lost.")
                               : m_quitHasSceneEdits
                                   ? SelectDebugText(language, "再生の前に変えた場面を保存していない。（再生中に変わった値は保存しない）",
                                         "Scene changes made before playing are not saved. (Values changed while playing are not saved.)")
                                   : SelectDebugText(language, "再生の前に変えた Material を保存していない。（再生中に変わった値は保存しない）",
                                         "Material changes made before playing are not saved. (Values changed while playing are not saved.)"));
        if (!m_hasPlayBackup && m_isQuitUndecided) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "（止めても、再生の前に変えた形に戻せないことがある）",
                "(Stopping may not bring back the changes made before playing)"));
        }
        else if (!m_hasPlayBackup) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "（この場面は、止めても再生の前に変えた形に戻せない）",
                "(This scene cannot go back to the changes made before playing, even if you stop)"));
        }
        ShowQuitMaterialLines(language);
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        // 「保存して終わる」: 止めて戻した後に、全部確かめ、Material → 場面の順に書き、全部書けたら終わる（R6）。
        // 編集が残る写しが無い場面は、戻した形が再生の前の変更を持たないので押せない
        const bool canSaveAndQuit = m_hasPlayBackup && m_store.IsWritable();
        ImGui::BeginDisabled(!canSaveAndQuit);
        const bool isSavePressed = ImGui::Button(SelectDebugText(language, "保存して終わる###Save", "Save and quit###Save"));
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool isDiscardPressed = ImGui::Button(SelectDebugText(language, "保存しないで終わる###Discard", "Quit without saving###Discard"));
        ImGui::SameLine();
        const bool isCancelPressed = ImGui::Button(SelectDebugText(language, "やめる（Esc）###Cancel", "Cancel (Esc)###Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (isSavePressed && canSaveAndQuit) {
            ImGui::CloseCurrentPopup();
            SaveAndQuitAfterStop();
        }
        else if (isDiscardPressed) {
            ImGui::CloseCurrentPopup();
            ContinueWithoutSaving();
        }
        else if (isCancelPressed) {
            ImGui::CloseCurrentPopup();
            CancelConfirm();
        }
        ImGui::EndPopup();
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
