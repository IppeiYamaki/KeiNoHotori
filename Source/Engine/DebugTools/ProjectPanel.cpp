#include "Engine/DebugTools/ProjectPanel.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <format>
#include <functional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

#include "Engine/DebugTools/AssetDebugText.h"
#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/DebugTools/EditorDragDrop.h"
#include "Engine/DebugTools/MaterialAssetInspect.h"
#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/Resources/AssetDecoding.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Platform/Audio/AudioSystem.h"
#include "Engine/Platform/Audio/SoundClip.h"
#include "Engine/Platform/UserDataFolder.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        constexpr float kTreeFirstWidth = 300.0f;                 ///< 木の欄の最初の幅（px。境目をドラッグして変えられる）
        constexpr float kDetailThumbnailPixels = 128.0f;          ///< 詳細の縮小の絵の長い辺（px）
        constexpr float kFilterWidthInFonts = 14.0f;              ///< 絞り込みの欄の幅（字の大きさの倍）
        constexpr float kPlacementShaderWidthInFonts = 5.0f;      ///< 「場面に置く」のシェーダーの選びの幅（字の大きさの倍）
        constexpr float kTextPreviewMinLines = 8.0f;              ///< 文字の下見の欄の最小の高さ（行。窓が低くても、これだけは出す）
        constexpr std::string_view kPrivateFolder = "private";    ///< Game の資産の、再配布できない素材のフォルダ（FW12-AST-001。英字の小文字で比べる）
        constexpr ImVec4 kWarningColor(1.0f, 0.85f, 0.35f, 1.0f); ///< 注意の文字の色
        constexpr float kConfirmWrapInFonts = 28.0f;              ///< 場面の切り替えの確かめの窓の、文の折り返しの幅（字の大きさの倍）

        /// @brief 種類の文字。
        [[nodiscard]] const char* GetKindLabel(ProjectFileKind kind, DebugLanguage language) {
            switch (kind) {
            case ProjectFileKind::Folder:
                return SelectDebugText(language, "フォルダ", "Folder");
            case ProjectFileKind::Texture:
                return SelectDebugText(language, "テクスチャ", "Texture");
            case ProjectFileKind::Mesh:
                return SelectDebugText(language, "形（Mesh）", "Mesh");
            case ProjectFileKind::Motion:
                return SelectDebugText(language, "モーション", "Motion");
            case ProjectFileKind::Sound:
                return SelectDebugText(language, "音", "Sound");
            case ProjectFileKind::ShaderSource:
                return SelectDebugText(language, "シェーダーの元", "Shader source");
            case ProjectFileKind::Text:
                return SelectDebugText(language, "文字", "Text");
            case ProjectFileKind::Code:
                return SelectDebugText(language, "コード", "Code");
            default:
                return SelectDebugText(language, "その他", "Other");
            }
        }

        /// @brief 試しに読むときの裏読みの頼みの種類（試しに読めない種類なら空。形のファイルは Model（形と、材質が使うテクスチャ。Material は作らない））。
        /// @brief ファイルの種類の、引っ張って置くときの中身の種類（置ける資産でなければ nullptr）。
        [[nodiscard]] const char* FindProjectAssetPayload(ProjectFileKind kind) {
            switch (kind) {
            case ProjectFileKind::Texture: return FindEditorAssetPayload(AssetKind::Texture);
            case ProjectFileKind::Mesh: return FindEditorAssetPayload(AssetKind::Mesh);
            case ProjectFileKind::Motion: return FindEditorAssetPayload(AssetKind::Motion);
            case ProjectFileKind::Sound: return FindEditorAssetPayload(AssetKind::Sound);
            default: return nullptr;
            }
        }

        [[nodiscard]] std::optional<AssetRequestKind> GetTryLoadKind(ProjectFileKind kind) {
            switch (kind) {
            case ProjectFileKind::Texture:
                return AssetRequestKind::Texture;
            case ProjectFileKind::Mesh:
                return AssetRequestKind::Model;
            case ProjectFileKind::Motion:
                return AssetRequestKind::Motion;
            case ProjectFileKind::Sound:
                return AssetRequestKind::Sound;
            default:
                return std::nullopt;
            }
        }

        /// @brief Texture の縮小の絵（規範 FW12-GPU-002: Texture の SRV の枡の GPU のハンドルを、そのまま ImTextureID にする。枡を増やさない）。
        ///        ImGui は見た目の色で 8 ビットの出力に混ぜるので、見た目の値のまま読む SRV を渡す（色の絵の場面の SRV は線形の値を読み、暗く出る。9e1）。
        void ShowTextureImage(const Texture& texture, float longSide) {
            const Vector2 size = FitTextureSize(texture, longSide);
            ImGui::Image(ImTextureRef(static_cast<ImTextureID>(texture.GetDisplaySrvGpuPointer())), ImVec2(size.x, size.y));
        }

        /// @brief 直前の項目の説明を出す（押せない項目でも出す。押せないわけを見せるため）。
        void SetTooltipEvenIfDisabled(const char* text) {
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", text);
            }
        }

        /// @brief 相対パスの最初の部分が Private か（英字の大文字と小文字は区別しない）。
        [[nodiscard]] bool IsUnderPrivateFolder(const std::filesystem::path& relativePath) {
            if (relativePath.empty()) {
                return false;
            }
            std::string first = PathToUtf8(*relativePath.begin());
            std::transform(first.begin(), first.end(), first.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
            return first == kPrivateFolder;
        }

        /// @brief ImGui の ID にする、文字のハッシュ（ptr_id の形で渡す。文字の ID と違い、### を特別に扱わない）。
        [[nodiscard]] const void* MakeHashId(std::string_view text) {
            return reinterpret_cast<const void*>(static_cast<std::uintptr_t>(std::hash<std::string_view>{}(text)));
        }

        /// @brief パスの一部を、英字を小文字にした UTF-8 にする（比べるため）。
        [[nodiscard]] std::string ToLowerUtf8(const std::filesystem::path& path) {
            std::string text = PathToUtf8(path);
            std::transform(text.begin(), text.end(), text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
            return text;
        }

        /// @brief 「パスをコピー」で写す文字（根からの相対パス。/ 区切り。Load* に書く形）。シェーダーの元の .hlsl だけは ShaderDesc に書く形にする
        ///        （AssetManager::LoadShader は、Game の物を Assets/Shaders からの相対パスで、Engine の物を EngineAssets/Shaders/<名前> で受けるため）。
        [[nodiscard]] std::string MakeCopyText(const ProjectRootDesc& root, const ProjectFileEntry& entry) {
            if (entry.m_kind == ProjectFileKind::ShaderSource && ToLowerUtf8(entry.m_relativePath.extension()) == ".hlsl") {
                if (root.m_kind == ProjectRootKind::EngineAssets) {
                    return ToDisplayPath(std::filesystem::path("EngineAssets") / entry.m_relativePath);
                }
                // Game の物は、頭の Shaders を外す（Assets/Shaders の外の .hlsl は LoadShader で読めないので、根からの相対パスのまま）
                auto part = entry.m_relativePath.begin();
                if (root.m_kind == ProjectRootKind::GameAssets && part != entry.m_relativePath.end() && ToLowerUtf8(*part) == "shaders") {
                    std::filesystem::path rest;
                    for (++part; part != entry.m_relativePath.end(); ++part) {
                        rest /= *part;
                    }
                    return ToDisplayPath(rest);
                }
            }
            return ToDisplayPath(entry.m_relativePath);
        }

        /// @brief 窓に出すパス（根の名前 + / 区切りの相対パス）。
        [[nodiscard]] std::string MakeShownPath(const ProjectRootDesc& root, const ProjectFileEntry& entry) {
            return entry.m_relativePath.empty() ? root.m_name : root.m_name + "/" + ToDisplayPath(entry.m_relativePath);
        }

        /// @brief フォルダの中のファイルの数と合計の大きさ（子孫を全部。木に入った分だけ）。
        void SumFolder(const ProjectFileTree& tree, std::size_t index, std::size_t& fileCount, std::uint64_t& totalBytes) {
            for (const std::size_t child : tree.m_entries[index].m_children) {
                const ProjectFileEntry& entry = tree.m_entries[child];
                if (entry.m_kind == ProjectFileKind::Folder) {
                    SumFolder(tree, child, fileCount, totalBytes);
                }
                else {
                    ++fileCount;
                    totalBytes += entry.m_bytes;
                }
            }
        }

        /// @brief ボタンの行（最初のボタンは行の頭に、2 つ目からは前のボタンの右に並べる）。
        class ActionRow final {
        public:
            void Next() {
                if (!m_isFirst) {
                    ImGui::SameLine();
                }
                m_isFirst = false;
            }

        private:
            bool m_isFirst = true;
        };

        /// @brief / 区切りのパスから、最後の部分の拡張子を除いた物（場面の定義のファイルを、.h と .cpp のどちらでも当てるため）。
        [[nodiscard]] std::string_view RemoveExtension(std::string_view path) {
            const std::size_t dot = path.rfind('.');
            const std::size_t slash = path.rfind('/');
            return dot != std::string_view::npos && (slash == std::string_view::npos || dot > slash) ? path.substr(0, dot) : path;
        }

        /// @brief キャッシュの鍵（TryMakeAssetKey の鍵のパスの文字。無ければ空）。
        [[nodiscard]] std::filesystem::path::string_type MakeCacheKey(const std::filesystem::path& relativePath) {
            std::filesystem::path relative;
            std::filesystem::path key;
            return TryMakeAssetKey(relativePath, relative, key) ? key.native() : std::filesystem::path::string_type();
        }
    } // namespace

    const char* ProjectPanel::GetWindowTitle(DebugLanguage language) { return SelectDebugText(language, "プロジェクト###Project", "Project"); }

    ProjectPanel::ProjectPanel(DebugImGuiSystem& imGuiSystem, AssetManager& assetManager, AudioSystem& audioSystem, std::vector<ProjectRootDesc> roots)
        : m_imGuiSystem(&imGuiSystem)
        , m_assetManager(&assetManager)
        , m_audioSystem(&audioSystem) {
        for (ProjectRootDesc& desc : roots) {
            Root root;
            root.m_desc = std::move(desc);
            m_roots.push_back(std::move(root));
        }
        // 既定の配置では真ん中の下（ログと資産の窓とタブで並ぶ。手で直した配置には、足した窓だけが入る。8c-2）。4 列の配置では真ん中の右の列の上（9l）
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::Project);
    }

    ProjectPanel::~ProjectPanel() {
        StopPreview();
        ReleaseTryLoad();
        ReleaseShownTextures();
    }

    void ProjectPanel::SetEnabled(bool isEnabled) {
        m_isEnabled = isEnabled;
        // 縮小のテクスチャは、このフレームの ImDrawList に枡の GPU のハンドルが積まれているかもしれないので、ここでは手放さない（Draw の後に ReleaseShownTextures）
        if (!isEnabled) {
            StopPreview();
            ReleaseTryLoad();
        }
    }

    void ProjectPanel::Show() {
        // 鳴り終わった試しの音は、声と音を手放す。Debug の停止と一時停止の間（8c-2b。AudioSystem が音の全体を止めている）も止める（資産の窓と同じ。
        // 止めている間は声が進まず鳴り終わらないので、残すと ▷ を押した時に遅れて鳴る）
        if (m_preview.HasVoice() && ((!m_preview.IsPlaying() && !m_preview.IsPaused()) || m_audioSystem->IsPaused())) {
            StopPreview();
        }
        if (!m_isEnabled) {
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        bool isOpen = true;
        if (m_isRevealScenesPending) {
            ImGui::SetNextWindowFocus();
        }
        if (ImGui::Begin(GetWindowTitle(language), &isOpen)) {
            // 窓が初めて見えたフレームに調べる（隠れている間は調べない）
            if (!m_hasScanned) {
                Rescan();
            }
            ApplyPendingAssetSelect();
            // ファイル > 開く: Game の資産の Scenes のフォルダを選ぶ（無ければ根を選ぶ。エンジン化の E2 ⑤）
            if (m_isRevealScenesPending) {
                m_isRevealScenesPending = false;
                for (std::size_t rootIndex = 0; rootIndex < m_roots.size(); ++rootIndex) {
                    if (m_roots[rootIndex].m_desc.m_kind != ProjectRootKind::GameAssets) {
                        continue;
                    }
                    const std::vector<ProjectFileEntry>& entries = m_roots[rootIndex].m_tree.m_entries;
                    std::size_t found = 0;
                    for (std::size_t index = 0; index < entries.size(); ++index) {
                        if (entries[index].m_kind == ProjectFileKind::Folder && entries[index].m_relativePath == std::filesystem::path(L"Scenes")) {
                            found = index;
                            break;
                        }
                    }
                    if (!entries.empty()) {
                        m_selection = Selection{ rootIndex, found };
                        m_selectedSceneItem.reset();
                        m_revealEntry = Selection{ rootIndex, found };
                    }
                }
            }
            ShowToolbar(language);
            ApplyFilter(false);
            // キャッシュの写し（持ち主を増やさない weak_ptr。lock はこのフレームの中だけ）と、鍵からの表
            const std::vector<AssetCacheEntry> cacheEntries = m_assetManager->CollectCacheEntries();
            CacheIndex cacheIndex;
            for (std::size_t index = 0; index < cacheEntries.size(); ++index) {
                const std::filesystem::path::string_type key = MakeCacheKey(cacheEntries[index].m_relativePath);
                if (key.empty()) {
                    continue;
                }
                // 同じパスを色とデータで読んだテクスチャは 2 行ある（9e1）。持ち主の多い方（生きている方）を出す
                const auto [found, isInserted] = cacheIndex.try_emplace(key, index);
                if (!isInserted && cacheEntries[index].m_useCount > cacheEntries[found->second].m_useCount) {
                    found->second = index;
                }
            }
            // 左に木（境目をドラッグして幅を変えられる）、右に選んだ物の詳細
            if (ImGui::BeginChild("Tree", ImVec2(kTreeFirstWidth, 0.0f), ImGuiChildFlags_ResizeX | ImGuiChildFlags_Borders)) {
                for (std::size_t rootIndex = 0; rootIndex < m_roots.size(); ++rootIndex) {
                    ImGui::PushID(static_cast<int>(rootIndex));
                    ShowTreeNode(rootIndex, 0, cacheEntries, cacheIndex, language);
                    ImGui::PopID();
                }
                // ファイルの根の後ろに、場面（C++ のクラス）の項目（Game が並べた物）
                if (!m_sceneItems.empty()) {
                    ImGui::PushID("Scenes");
                    ShowSceneRoot(language);
                    ImGui::PopID();
                }
                ShowTreeBackgroundMenu(language);
            }
            ImGui::EndChild();
            // 選んだ物が変わったら（木のクリックか「更新」）、試しに読んだ物と試しの音を手放す（持つのは、選んでいる 1 件の物だけ）
            if (m_tryLoad && !IsSelected(m_tryLoad->m_root, m_tryLoad->m_relativePath)) {
                ReleaseTryLoad();
            }
            if (m_preview.HasVoice() && !IsSelected(m_previewRoot, m_previewPath)) {
                StopPreview();
            }
            ImGui::SameLine();
            if (ImGui::BeginChild("Details", ImVec2(0.0f, 0.0f))) {
                ShowDetails(cacheEntries, cacheIndex, language);
            }
            ImGui::EndChild();
            // 場面の切り替えの確かめの窓（ダブルクリックか「この場面に切り替える」で、変えた印が立っていたとき。レーン J）
            ShowSceneSwitchConfirm(language);
        }
        ImGui::End();
        // 窓の × で閉じたら、「デバッグ」の窓のチェックと同じく出さない
        if (!isOpen) {
            SetEnabled(false);
        }
    }

    void ProjectPanel::Rescan() {
        // 選んでいた物は、同じ根の同じ相対パスの物を選び直す（消えていれば選ばない）
        std::optional<std::pair<std::size_t, std::filesystem::path>> previous;
        if (m_selection) {
            previous.emplace(m_selection->m_root, m_roots[m_selection->m_root].m_tree.m_entries[m_selection->m_entry].m_relativePath);
        }
        m_selection.reset();
        // 番号が変わるので、1 回だけ見せる行の覚え（SelectGameAsset）も外す（頼みが残っていれば、調べ直した後に当て直す）
        m_revealFileEntry.reset();
        m_revealFileAncestors.clear();
        for (Root& root : m_roots) {
            root.m_tree = ScanProjectFolder(root.m_desc.m_sourceDirectory, root.m_desc.m_name);
        }
        if (previous && previous->first < m_roots.size()) {
            const std::vector<ProjectFileEntry>& entries = m_roots[previous->first].m_tree.m_entries;
            for (std::size_t index = 0; index < entries.size(); ++index) {
                if (entries[index].m_relativePath == previous->second) {
                    m_selection = Selection{ previous->first, index };
                    break;
                }
            }
        }
        m_hasScanned = true;
        RebuildSceneFileItems();
        // 文字の下見は、次に出すときに読み直す（ファイルが変わったかもしれない）
        m_textPreview.reset();
        ApplyFilter(true);
    }

    void ProjectPanel::ApplyFilter(bool force) {
        const std::string filter(m_filter.data());
        if (!force && filter == m_appliedFilter) {
            return;
        }
        m_appliedFilter = filter;
        for (Root& root : m_roots) {
            root.m_visible = FilterProjectFileTree(root.m_tree, m_appliedFilter);
        }
    }

    void ProjectPanel::ShowToolbar(DebugLanguage language) {
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * kFilterWidthInFonts);
        ImGui::InputTextWithHint("##Filter", SelectDebugText(language, "名前で絞り込む", "Filter by name"), m_filter.data(), m_filter.size());
        ImGui::SameLine();
        if (ImGui::Button(SelectDebugText(language, "更新###Refresh", "Refresh"))) {
            Rescan();
        }
        ImGui::SetItemTooltip("%s", SelectDebugText(language, "フォルダを調べ直し、選んでいる文字のファイルを読み直す（ファイルの見張りはしないので、足したり消したり直したりしたら押す）", "Scan the folders and read the selected text file again (files are not watched; press after adding, removing or editing files)"));
        // 上限で打ち切った根があれば、注意を出す
        const bool isTruncated = std::any_of(m_roots.begin(), m_roots.end(), [](const Root& root) { return root.m_tree.m_isTruncated; });
        if (isTruncated) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", SelectDebugText(language, "（ファイルが多いので、途中で打ち切った）", "(Too many files; the scan stopped early)"));
        }
    }

    void ProjectPanel::ShowTreeNode(std::size_t rootIndex, std::size_t entryIndex, const std::vector<AssetCacheEntry>& cacheEntries, const CacheIndex& cacheIndex,
        DebugLanguage language) {
        const Root& root = m_roots[rootIndex];
        if (entryIndex >= root.m_tree.m_entries.size() || (entryIndex < root.m_visible.size() && !root.m_visible[entryIndex])) {
            return;
        }
        const ProjectFileEntry& entry = root.m_tree.m_entries[entryIndex];
        const bool isFolder = entry.m_kind == ProjectFileKind::Folder;
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (!isFolder || entry.m_children.empty()) {
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        }
        if (entryIndex == 0) {
            flags |= ImGuiTreeNodeFlags_DefaultOpen;
        }
        if (m_selection && m_selection->m_root == rootIndex && m_selection->m_entry == entryIndex) {
            flags |= ImGuiTreeNodeFlags_Selected;
        }
        // 絞り込みの間は、当たった物の先祖を開いて見せる。ファイル > 開くで選んだフォルダは、1 回だけ開いて見せる（エンジン化の E2 ⑤）
        if (isFolder && !m_appliedFilter.empty()) {
            ImGui::SetNextItemOpen(true);
        }
        if (isFolder && m_revealEntry && m_revealEntry->m_root == rootIndex && m_revealEntry->m_entry == entryIndex) {
            ImGui::SetNextItemOpen(true);
            ImGui::SetScrollHereY();
            m_revealEntry.reset();
        }
        // 作った物を見せる（SelectGameAsset）: 先祖のフォルダを 1 回だけ開く
        if (isFolder && rootIndex == m_revealFileRoot) {
            if (const auto found = std::find(m_revealFileAncestors.begin(), m_revealFileAncestors.end(), entryIndex); found != m_revealFileAncestors.end()) {
                ImGui::SetNextItemOpen(true);
                m_revealFileAncestors.erase(found);
            }
        }
        // 名前の後ろの印: 読み込んである物は ●、リンクのフォルダは →（中に入らない）、根のフォルダが無ければ「見つからない」
        std::string label = entry.m_name;
        if (entryIndex == 0 && root.m_tree.m_isRootMissing) {
            label += SelectDebugText(language, "（見つからない）", " (not found)");
        }
        if (entry.m_isLink) {
            label += SelectDebugText(language, " →", " ->");
        }
        if (const AssetCacheEntry* cacheEntry = FindCacheEntry(root, entry, cacheEntries, cacheIndex); cacheEntry != nullptr && cacheEntry->m_useCount > 0) {
            label += SelectDebugText(language, " ●", " *");
        }
        // 保存していない Material の資産は、名前の後ろに *（M3）
        if (!m_unsavedMaterialKeys.empty() && root.m_desc.m_kind == ProjectRootKind::GameAssets && entry.m_kind != ProjectFileKind::Folder &&
            IsMaterialAssetFile(entry.m_relativePath)) {
            const std::filesystem::path::string_type key = MakeCacheKey(entry.m_relativePath);
            if (!key.empty() && std::ranges::find(m_unsavedMaterialKeys, key) != m_unsavedMaterialKeys.end()) {
                label += " *";
            }
        }
        // 場面の定義のファイル（Source の根）は、場面の印（レーン J）
        if (FindSceneItemForFile(root, entry)) {
            label += SelectDebugText(language, "（場面）", " (scene)");
        }
        // ID は名前のハッシュ（ptr_id の形。名前に ## や % があっても、ID と書式が壊れない。親の ID の下で兄弟の名前は重ならないので、「更新」で項目の
        // 番号がずれても、開いていたフォルダの開閉の覚えが別のフォルダへ移らない）
        const bool isOpen = ImGui::TreeNodeEx(MakeHashId(entry.m_name), flags, "%s", label.c_str());
        if (m_revealFileEntry == entryIndex && rootIndex == m_revealFileRoot) {
            ImGui::SetScrollHereY();
            m_revealFileEntry.reset();
        }
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
            m_selection = Selection{ rootIndex, entryIndex };
            m_selectedSceneItem.reset();
            // Game の資産の Material の資産は、インスペクターに出す頼みにする（同じ行を押し直しても出す。窓はファイルを書かない。Material の資産をインスペクターで直す M1）
            if (root.m_desc.m_kind == ProjectRootKind::GameAssets && entry.m_kind != ProjectFileKind::Folder && IsMaterialAssetFile(entry.m_relativePath)) {
                m_materialSelected = entry.m_relativePath;
            }
        }
        // Game の資産の行を引っ張ると、インスペクターの資産の欄に置ける（中身は Assets からの相対パス。エンジン化の E2 ②）
        // .prefab.json は、Scene の窓と階層に置く荷（エンジン化の E2 ⑥）
        const bool isPrefabFile = root.m_desc.m_kind == ProjectRootKind::GameAssets && entry.m_relativePath.filename().wstring().ends_with(L".prefab.json");
        if (const char* const payloadType = isPrefabFile ? kEditorPrefabPayload : root.m_desc.m_kind == ProjectRootKind::GameAssets ? FindProjectAssetPayload(entry.m_kind) : nullptr;
            payloadType != nullptr && ImGui::BeginDragDropSource()) {
            const std::string reference = WideToUtf8(entry.m_relativePath.generic_wstring());
            ImGui::SetDragDropPayload(payloadType, reference.data(), reference.size());
            ImGui::TextUnformatted(entry.m_name.c_str());
            ImGui::EndDragDropSource();
        }
        HandleTreeItemInput(rootIndex, entryIndex, language);
        if (isOpen && (flags & ImGuiTreeNodeFlags_NoTreePushOnOpen) == 0) {
            for (const std::size_t child : entry.m_children) {
                ShowTreeNode(rootIndex, child, cacheEntries, cacheIndex, language);
            }
            ImGui::TreePop();
        }
    }

    void ProjectPanel::ShowDetails(const std::vector<AssetCacheEntry>& cacheEntries, const CacheIndex& cacheIndex, DebugLanguage language) {
        if (m_selectedSceneItem) {
            ShowSceneDetails(language);
            return;
        }
        if (!m_selection || m_selection->m_root >= m_roots.size() || m_selection->m_entry >= m_roots[m_selection->m_root].m_tree.m_entries.size()) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "左の木で、ファイルかフォルダを選ぶ", "Select a file or folder in the tree"));
            return;
        }
        const Root& root = m_roots[m_selection->m_root];
        const ProjectFileEntry& entry = root.m_tree.m_entries[m_selection->m_entry];
        const std::string shownPath = MakeShownPath(root.m_desc, entry);
        ImGui::TextUnformatted(shownPath.c_str());
        // 題名の右クリックで、木の行と同じメニュー（レーン J）
        ImGui::OpenPopupOnItemClick("DetailsMenu", ImGuiPopupFlags_MouseButtonRight);
        if (ImGui::BeginPopup("DetailsMenu")) {
            ShowFileContextMenu(m_selection->m_root, m_selection->m_entry, language);
            ImGui::EndPopup();
        }
        ImGui::Separator();
        if (m_selection->m_entry == 0 && root.m_tree.m_isRootMissing) {
            // 根のフォルダが無い（リポジトリの物は、実行ファイルを Build/x64/<構成>/ の外へ写して走らせた、など）
            if (root.m_desc.m_kind == ProjectRootKind::UserData) {
                ImGui::TextWrapped("%s", SelectDebugText(language, "フォルダが見つからない。", "Folder not found."));
            }
            else {
                ImGui::TextWrapped("%s", SelectDebugText(language, "フォルダが見つからない。実行ファイルから 3 段上をリポジトリとして探す（Build/x64/<構成>/ で走らせる）。", "Folder not found. The repository is assumed to be three levels above the executable (run it from Build/x64/<configuration>/)."));
            }
            const std::string sourcePath = PathToUtf8(root.m_desc.m_sourceDirectory);
            ImGui::TextDisabled("%s", sourcePath.c_str());
            return;
        }
        ImGui::Text("%s: %s", SelectDebugText(language, "種類", "Kind"), GetKindLabel(entry.m_kind, language));
        // 根のフォルダは、どこを見ているか（利用者のフォルダは、何のフォルダかも）を出す
        if (m_selection->m_entry == 0) {
            if (root.m_desc.m_kind == ProjectRootKind::UserData) {
                ImGui::TextWrapped("%s", SelectDebugText(language, "利用者のフォルダ（設定とセーブ。SaveStore が書く。この窓は読むだけ）", "User data folder (settings and saves written by SaveStore; this window only reads it)"));
            }
            const std::string sourcePath = PathToUtf8(root.m_desc.m_sourceDirectory.lexically_normal());
            ImGui::TextDisabled("%s", sourcePath.c_str());
        }
        const bool isFolder = entry.m_kind == ProjectFileKind::Folder;
        if (isFolder) {
            std::size_t fileCount = 0;
            std::uint64_t totalBytes = 0;
            SumFolder(root.m_tree, m_selection->m_entry, fileCount, totalBytes);
            ImGui::Text("%s: %zu  %s: %s", SelectDebugText(language, "中のファイル", "Files inside"), fileCount, SelectDebugText(language, "合計", "Total"),
                FormatBytes(totalBytes).c_str());
            if (entry.m_isLink) {
                ImGui::TextDisabled("%s", SelectDebugText(language, "リンクのフォルダ（輪を避けるため、中は調べない）", "Linked folder (not scanned, to avoid loops)"));
            }
        }
        else {
            ImGui::Text("%s: %s (%llu %s)", SelectDebugText(language, "大きさ", "Size"), FormatBytes(entry.m_bytes).c_str(), static_cast<unsigned long long>(entry.m_bytes),
                SelectDebugText(language, "バイト", "bytes"));
        }
        if (entry.m_writeTime) {
            const std::string time = FormatProjectFileTime(*entry.m_writeTime);
            ImGui::Text("%s: %s", SelectDebugText(language, "更新", "Modified"), time.c_str());
        }
        const AssetCacheEntry* cacheEntry = FindCacheEntry(root, entry, cacheEntries, cacheIndex);
        if (!isFolder) {
            ShowCopyState(root, entry, language);
            if (root.m_desc.m_kind == ProjectRootKind::GameAssets) {
                if (entry.m_kind == ProjectFileKind::ShaderSource) {
                    // Game のシェーダーは VS と PS の組で読み、キャッシュの名前は組の名前（Shaders/<VS の名前>+<PS の名前>）なので、1 本のファイルとは照らし合わせない
                    ImGui::TextWrapped("%s: %s", SelectDebugText(language, "キャッシュ", "Cache"),
                        SelectDebugText(language, "シェーダーは VS と PS の組で読むので、1 本のファイルとは照らし合わせない（資産の窓の「シェーダー」の表の Shaders/<VS の名前>+<PS の名前> の行を見る）",
                            "shaders are loaded as VS and PS pairs, so a single file is not matched (see the rows Shaders/<VS>+<PS> in the Shaders table of the asset window)"));
                }
                else {
                    ShowCacheState(cacheEntry, language);
                }
            }
        }
        // Game の資産の Private の下は、パスをコミットする物に書かない（FW12-AST-001）
        if (root.m_desc.m_kind == ProjectRootKind::GameAssets && IsUnderPrivateFolder(entry.m_relativePath)) {
            ImGui::TextColored(kWarningColor, "%s",
                SelectDebugText(language, "Private の下の物を指すパスは、コミットするコードと文書に書かない", "Do not write paths into Private in committed code or documents"));
        }
        // 場面の定義のファイルなら、どの場面かを出す（切り替えるボタンは、操作の行に出す。レーン J）
        if (const std::optional<std::size_t> sceneItem = FindSceneItemForFile(root, entry)) {
            ImGui::Text("%s: %s", SelectDebugText(language, "場面の定義", "Defines scene"), m_sceneItems[*sceneItem].m_name.c_str());
        }
        ImGui::Spacing();
        // ダブルクリックで何が起きるかと、右クリックの案内（「場所を開く」「パスをコピー」のボタンは、右クリックのメニューに移した。レーン J の問 6）。
        // エディターの名前は、もう探してあれば出す（案内のために vswhere を走らせない）
        {
            const ProjectOpenTarget target = isFolder ? ProjectOpenTarget::None : ClassifyProjectOpenTarget(entry.m_relativePath);
            std::string hint;
            if (isFolder) {
                hint = SelectDebugText(language, "ダブルクリックで開閉。右クリックで、場所を開く・パスをコピー", "Double-click to expand or collapse. Right-click to reveal it or copy the path");
            }
            else if (target == ProjectOpenTarget::CodeEditor || (target == ProjectOpenTarget::None && IsProjectTextPreviewable(entry.m_relativePath))) {
                std::string editorName = SelectDebugText(language, "既定のエディター", "the default editor");
                if (m_codeEditors) {
                    if (const std::size_t index = ResolveCodeEditorSetting(*m_codeEditors, m_codeEditorSetting).value_or(0); index < m_codeEditors->size()) {
                        editorName = (*m_codeEditors)[index].m_displayName;
                    }
                }
                hint = std::format("{}{}{}", SelectDebugText(language, "ダブルクリックで ", "Double-click to open it in "), editorName,
                    SelectDebugText(language, " で開く。右クリックで、ほかのエディター・場所を開く・パスをコピー", ". Right-click for other editors, Reveal and Copy path"));
            }
            else if (target == ProjectOpenTarget::Shell) {
                hint = SelectDebugText(language, "ダブルクリックで Windows のアプリで開く。右クリックで、場所を開く・パスをコピー", "Double-click to open it in the Windows app. Right-click to reveal it or copy the path");
            }
            else {
                hint = SelectDebugText(language, "右クリックで、場所を開く・パスをコピー", "Right-click to reveal it or copy the path");
            }
            ImGui::TextDisabled("%s", hint.c_str());
        }
        // 選んだファイルの操作（読み直す、試しに読む、鳴らす。8c-3 の ④）と、文字の下見
        if (!isFolder) {
            ShowActions(root, entry, cacheEntry, language);
            if (IsProjectTextPreviewable(entry.m_relativePath)) {
                ShowTextPreview(root, entry, language);
            }
        }
    }

    void ProjectPanel::ShowCopyState(const Root& root, const ProjectFileEntry& entry, DebugLanguage language) const {
        if (root.m_desc.m_copyDirectory.empty()) {
            return;
        }
        const char* label = SelectDebugText(language, "写し", "Copy");
        const std::optional<std::filesystem::path> copyRelative = MapProjectSourceToCopy(entry.m_relativePath);
        if (!copyRelative) {
            ImGui::Text("%s: %s", label, SelectDebugText(language, "写さない種類（ビルドが実行ファイルの隣に写さない）", "Not copied (the build does not copy this kind)"));
            return;
        }
        const std::filesystem::path copyPath = root.m_desc.m_copyDirectory / *copyRelative;
        std::error_code error;
        const bool exists = std::filesystem::is_regular_file(copyPath, error);
        if (error || !exists) {
            ImGui::Text("%s: %s", label, SelectDebugText(language, "無い（ビルドすると写る）", "Missing (build to copy it)"));
            return;
        }
        const std::filesystem::file_time_type copyTime = std::filesystem::last_write_time(copyPath, error);
        const bool isSourceNewer = !error && entry.m_writeTime && *entry.m_writeTime > copyTime;
        const std::string copyName = ToDisplayPath(copyRelative->filename());
        if (isSourceNewer) {
            ImGui::Text("%s: %s (%s)", label, SelectDebugText(language, "ある。元の方が新しい（ビルドすると写る）", "Present; the source is newer (build to copy it)"),
                copyName.c_str());
        }
        else {
            ImGui::Text("%s: %s (%s)", label, SelectDebugText(language, "ある", "Present"), copyName.c_str());
        }
    }

    void ProjectPanel::ShowCacheState(const AssetCacheEntry* cacheEntry, DebugLanguage language) {
        const char* label = SelectDebugText(language, "キャッシュ", "Cache");
        if (cacheEntry == nullptr) {
            ImGui::Text("%s: %s", label, SelectDebugText(language, "読んでいない", "Not loaded"));
            return;
        }
        // 括弧と区切りは言語で選ぶ（日本語のフォントが無いときは英語になるので、和文の字を英語に混ぜない）
        const char* open = SelectDebugText(language, "（", " (");
        const char* close = SelectDebugText(language, "）", ")");
        const char* separator = GetDebugListSeparator(language);
        if (cacheEntry->m_useCount <= 0) {
            ImGui::Text("%s: %s%s%s %u%s", label, SelectDebugText(language, "解放済み", "Released"), open, SelectDebugText(language, "読んだ回数", "loads"), cacheEntry->m_loadCount, close);
            return;
        }
        ImGui::Text("%s: %s%s%s %ld%s%s %u%s", label, SelectDebugText(language, "読んである", "Loaded"), open, SelectDebugText(language, "持ち主", "owners"), cacheEntry->m_useCount,
            separator, SelectDebugText(language, "読んだ回数", "loads"), cacheEntry->m_loadCount, close);
        // 中身（lock はこのフレームの中だけ。縮小の絵のテクスチャは、Draw の後まで持つ）
        if (const std::shared_ptr<Texture> texture = cacheEntry->m_texture.lock()) {
            // 色の空間（色の絵か、法線などのデータか。9e1）も出す
            const char* colorSpace = texture->GetColorSpace() == TextureColorSpace::Color ? SelectDebugText(language, "色", "color") : SelectDebugText(language, "データ", "data");
            ImGui::Text("%u x %u%s%s%s%s", texture->GetWidth(), texture->GetHeight(), separator, colorSpace, separator, FormatBytes(EstimateTextureBytes(*texture)).c_str());
            // 作れていないテクスチャ（読み直しで Create に失敗した物）は、SRV の枡が無いので絵を出さない（資産の窓と同じ）
            if (texture->IsCreated()) {
                ShowTextureImage(*texture, kDetailThumbnailPixels);
                m_shownTextures.push_back(texture);
            }
        }
        else if (const std::shared_ptr<Mesh> mesh = cacheEntry->m_mesh.lock()) {
            ImGui::TextUnformatted(DescribeMesh(*mesh, language).c_str());
        }
        else if (const std::shared_ptr<const MotionClip> motion = cacheEntry->m_motion.lock()) {
            ImGui::TextUnformatted(DescribeMotion(*motion, language).c_str());
        }
        else if (const std::shared_ptr<const SoundClip> sound = cacheEntry->m_sound.lock()) {
            ImGui::TextUnformatted(DescribeSound(*sound, language).c_str());
        }
        else if (const std::shared_ptr<Shader> shader = cacheEntry->m_shader.lock()) {
            ImGui::TextUnformatted(DescribeShader(*shader, language).c_str());
        }
    }

    void ProjectPanel::ShowActions(const Root& root, const ProjectFileEntry& entry, const AssetCacheEntry* cacheEntry, DebugLanguage language) {
        const bool isLoaded = cacheEntry != nullptr && cacheEntry->m_useCount > 0;
        // ボタンの行（「場所を開く」「パスをコピー」のボタンを右クリックに移したので、最初のボタンは行の頭に出す。レーン J）
        ActionRow row;
        // 場面の定義のファイルなら、この場面に切り替える（ダブルクリックはコードとして開く。レーン J の問 3）
        if (const std::optional<std::size_t> sceneItem = FindSceneItemForFile(root, entry)) {
            const ProjectSceneItem& item = m_sceneItems[*sceneItem];
            const bool canSwitch = item.m_switchTo && (!item.m_canSwitch || item.m_canSwitch());
            row.Next();
            ImGui::BeginDisabled(!canSwitch);
            if (ImGui::Button(SelectDebugText(language, "この場面に切り替える###Switch to scene", "Switch to scene"))) {
                RequestSceneSwitch(*sceneItem);
            }
            ImGui::EndDisabled();
            SetTooltipEvenIfDisabled(canSwitch ? SelectDebugText(language, "このファイルが定義する場面に、次のフレームで切り替える", "Switch to the scene this file defines in the next frame")
                                               : SelectDebugText(language, "前の切り替えの予約が済むまで押せない", "Wait until the previous scene switch is done"));
        }
        // 読み直す（読み込んであるテクスチャ。資産の窓と同じ口で、描画の後に Application が AssetManager::ReloadPendingTextures で読む。次のフレームから新しい絵。
        // glTF の埋め込みの画像は読み直せないが、木にはファイルしか出ないので、ここには来ない）
        if (entry.m_kind == ProjectFileKind::Texture && isLoaded && !cacheEntry->m_isEmbedded) {
            row.Next();
            if (ImGui::Button(SelectDebugText(language, "読み直す###Reload", "Reload"))) {
                m_assetManager->RequestTextureReload(cacheEntry->m_relativePath);
            }
            ImGui::SetItemTooltip("%s: %s", SelectDebugText(language, "読むフォルダ", "Reads from"), PathToUtf8(m_assetManager->GetAssetReloadRoot()).c_str());
        }
        // シェーダーを読み直す（F5 と同じ頼み。窓は印を持つだけで、Application が Show の後に受ける）
        if (entry.m_kind == ProjectFileKind::ShaderSource) {
            row.Next();
            if (ImGui::Button(SelectDebugText(language, "シェーダーを読み直す（F5）###Reload shaders", "Reload shaders"))) {
                m_isShaderReloadRequested = true;
            }
            ImGui::SetItemTooltip("%s", SelectDebugText(language, "F5 と同じ（使っているシェーダーを全部、元の .hlsl と .hlsli から読み直す。1 本だけは読み直せない。新しく足した .hlsl は、ビルドし直す）", "Same as F5 (reloads every shader in use from the .hlsl and .hlsli sources; one file cannot be reloaded alone; build again for a new .hlsl)"));
        }
        // 試しに読む・手放す（Assets のテクスチャ・形のファイル・モーション・音）
        const bool isTryLoaded = m_tryLoad.has_value() && IsSelected(m_tryLoad->m_root, m_tryLoad->m_relativePath);
        const std::optional<AssetRequestKind> requestKind = root.m_desc.m_kind == ProjectRootKind::GameAssets ? GetTryLoadKind(entry.m_kind) : std::nullopt;
        // 「手放す」は、このフレームの状態の行を出した後に手放す（押したフレームに、空にした持ち手を下の状態の行で読まないため）
        bool shouldReleaseTryLoad = false;
        if (isTryLoaded) {
            row.Next();
            if (ImGui::Button(SelectDebugText(language, "手放す###Release", "Release"))) {
                shouldReleaseTryLoad = true;
            }
            ImGui::SetItemTooltip("%s", SelectDebugText(language, "試しに読んだ物を手放す（ほかに使われていなければ、次のフレームで解放される）", "Release the test load (freed in the next frame unless something else uses it)"));
        }
        else if (requestKind && !isLoaded) {
            // ゲームと同じく写し（実行ファイルの隣）を読む。写しが無ければ押せない
            const std::optional<std::filesystem::path> copyRelative = MapProjectSourceToCopy(entry.m_relativePath);
            std::error_code error;
            const bool hasCopy = copyRelative && !root.m_desc.m_copyDirectory.empty() && std::filesystem::is_regular_file(root.m_desc.m_copyDirectory / *copyRelative, error) && !error;
            row.Next();
            ImGui::BeginDisabled(!hasCopy);
            if (ImGui::Button(SelectDebugText(language, "試しに読む###Try load", "Try load"))) {
                const AssetRequest request{ *requestKind, *copyRelative };
                m_tryLoad = TryLoad{ m_selection->m_root, entry.m_relativePath, m_assetManager->RequestPreload(std::span<const AssetRequest>(&request, 1)) };
            }
            ImGui::EndDisabled();
            SetTooltipEvenIfDisabled(hasCopy ? SelectDebugText(language, "ゲームと同じ口（裏読み）で読む（形のファイルは、材質が使うテクスチャも読む。Material は作らず、場面にも置かない）",
                                                   "Load it the same way as the game (in the background; mesh files also load the textures their materials use; no Material is made and nothing is placed in the scene)")
                                             : SelectDebugText(language, "写しが無いので読めない（ビルドすると写る）", "Cannot load it: the copy is missing (build to copy it)"));
        }
        // 場面に置く（Assets の形のファイル）・選んだ物に付ける（Assets の、モーションとして読めるファイル。.fbx は両方が出る）。窓は頼みを持つだけで、
        // Application が Show の後に受けて、場面に置く（9m7）。ゲームと同じく写し（実行ファイルの隣）を読むので、写しが無ければ押せない
        if (root.m_desc.m_kind == ProjectRootKind::GameAssets) {
            const std::optional<std::filesystem::path> assetPath = MapProjectSourceToCopy(entry.m_relativePath);
            std::error_code copyError;
            const bool hasAssetCopy =
                assetPath && !root.m_desc.m_copyDirectory.empty() && std::filesystem::is_regular_file(root.m_desc.m_copyDirectory / *assetPath, copyError) && !copyError;
            const char* const noCopyText = SelectDebugText(language, "写しが無いので読めない（ビルドすると写る）", "Cannot load it: the copy is missing (build to copy it)");
            const char* const switchPendingText = SelectDebugText(language, "場面の切り替えを待っている間は使えない（置いた物は、切り替えで消える）",
                "Cannot use it while a scene switch is pending (what you place would disappear with the switch)");
            // .fbx は、形もモーションも入りうるので両方のボタンが出る（どちらが入っているかは、読むまで分からない。単位 ① のレビューの C14）
            const bool isFbx = entry.m_kind == ProjectFileKind::Mesh && IsProjectMotionFile(entry.m_relativePath); // 形でモーションでもあるのは .fbx だけ（大文字小文字を問わない）
            if (entry.m_kind == ProjectFileKind::Mesh) {
                // MToon の選びは .vrm のときだけ（ほかの形式は陰の色の値を持たない）。ほかの形式を選んでいる間は、自動として扱う
                const bool isVrmFile = IsVrmModelPath(entry.m_relativePath);
                const PlacementShader placementShader = m_placementShader == PlacementShader::MToon && !isVrmFile ? PlacementShader::Automatic : m_placementShader;
                row.Next();
                ImGui::BeginDisabled(!hasAssetCopy || !m_sceneContext.m_hasScene || m_sceneContext.m_isSceneSwitchPending);
                if (ImGui::Button(SelectDebugText(language, "場面に置く###Place in scene", "Place in scene"))) {
                    m_sceneAction = ProjectSceneAction{ ProjectSceneAction::Kind::PlaceModel, *assetPath, placementShader };
                }
                ImGui::EndDisabled();
                if (!hasAssetCopy) {
                    SetTooltipEvenIfDisabled(noCopyText);
                }
                else if (!m_sceneContext.m_hasScene) {
                    SetTooltipEvenIfDisabled(SelectDebugText(language, "場面が無いので置けない", "Cannot place it: there is no scene"));
                }
                else if (m_sceneContext.m_isSceneSwitchPending) {
                    SetTooltipEvenIfDisabled(switchPendingText);
                }
                else {
                    const std::string text = std::format("{}{}",
                        SelectDebugText(language,
                            "形と材質を読み、今の場面の原点に 1 つの物として置いて、階層で選ぶ（シェーダーは右の選びで決める。骨のある形には Animator も付く。"
                            "確かめのための物で、停止（□）で場面を作り直すと消える）",
                            "Load the mesh and its materials, place it at the origin of the current scene as one object and select it (the shader is the choice on the right; "
                            "an Animator is added when the mesh has bones. It is for checking only and disappears when Stop rebuilds the scene)"),
                        isFbx ? SelectDebugText(language, "。アニメだけの .fbx（形の無い物）は置けない（Error。「選んだ物に付ける」で使う）",
                                    ". An .fbx with only animation (no mesh) cannot be placed (Error; use Attach to selection)")
                              : "");
                    SetTooltipEvenIfDisabled(text.c_str());
                }
                // 置くときのシェーダー（自動は .pmx が Toon、.vrm が MToon、ほかは PBR）
                row.Next();
                const auto shaderLabel = [language](PlacementShader shader) {
                    switch (shader) {
                    case PlacementShader::Toon:
                        return "Toon";
                    case PlacementShader::Pbr:
                        return "PBR";
                    case PlacementShader::MToon:
                        return "MToon";
                    case PlacementShader::Lit:
                        return "Lit";
                    case PlacementShader::Automatic:
                    default:
                        return SelectDebugText(language, "自動", "Auto");
                    }
                };
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * kPlacementShaderWidthInFonts);
                if (ImGui::BeginCombo("##Placement shader", shaderLabel(placementShader))) {
                    for (const PlacementShader shader : { PlacementShader::Automatic, PlacementShader::MToon, PlacementShader::Toon, PlacementShader::Pbr, PlacementShader::Lit }) {
                        if (shader == PlacementShader::MToon && !isVrmFile) {
                            continue;
                        }
                        if (ImGui::Selectable(shaderLabel(shader), shader == placementShader)) {
                            m_placementShader = shader;
                        }
                    }
                    ImGui::EndCombo();
                }
                SetTooltipEvenIfDisabled(SelectDebugText(language, "「場面に置く」で材質を読むシェーダー（自動は .pmx が Toon、.vrm が MToon、ほかは PBR。MToon は .vrm のときだけ選べる）",
                    "The shader that Place in scene loads the materials with (Auto: Toon for .pmx, MToon for .vrm, PBR for the others; MToon is offered only for .vrm)"));
            }
            if (IsProjectMotionFile(entry.m_relativePath)) {
                const bool hasTarget = m_sceneContext.m_hasAttachTarget;
                row.Next();
                ImGui::BeginDisabled(!hasAssetCopy || !hasTarget || m_sceneContext.m_isSceneSwitchPending);
                if (ImGui::Button(SelectDebugText(language, "選んだ物に付ける###Attach to selection", "Attach to selection"))) {
                    m_sceneAction = ProjectSceneAction{ ProjectSceneAction::Kind::AttachMotion, *assetPath };
                }
                ImGui::EndDisabled();
                if (!hasAssetCopy) {
                    SetTooltipEvenIfDisabled(noCopyText);
                }
                else if (!hasTarget) {
                    SetTooltipEvenIfDisabled(SelectDebugText(language, "階層で、骨のある物（Animator に骨の表を渡してある物）を選ぶと押せる", "Select an object with bones (an Animator with a skeleton) in the hierarchy first"));
                }
                else if (m_sceneContext.m_isSceneSwitchPending) {
                    SetTooltipEvenIfDisabled(switchPendingText);
                }
                else {
                    const std::string targetName =
                        m_sceneContext.m_attachTargetName.empty() ? std::string(SelectDebugText(language, "（名前の無い物）", "(an object without a name)")) : m_sceneContext.m_attachTargetName;
                    const std::string text = std::format("{}: {}{}", SelectDebugText(language, "モーションとして読み、選んでいる物の Animator に付けて、ループで再生する（停止の間は動かない。▷ で再生する）。付ける物", "Load it as a motion, attach it to the Animator of the selected object and play it in a loop (it does not move while stopped; press Play). Target"),
                        targetName,
                        isFbx ? SelectDebugText(language, "。形だけの .fbx（アニメの無い物）は付けられない（Error）", ". An .fbx with only a mesh (no animation) cannot be attached (Error)") : "");
                    SetTooltipEvenIfDisabled(text.c_str());
                }
            }
        }
        // 鳴らす・止める（読み込んである音。資産の窓と同じく、効果音のバス。停止と一時停止の間（8c-2b）は、音の全体を止めているので押せない）
        if (entry.m_kind == ProjectFileKind::Sound && isLoaded) {
            row.Next();
            if (m_preview.HasVoice() && IsSelected(m_previewRoot, m_previewPath)) {
                if (ImGui::Button(SelectDebugText(language, "止める###Stop", "Stop"))) {
                    StopPreview();
                }
            }
            else {
                const bool canPlay = m_audioSystem->IsInitialized() && !m_audioSystem->IsPaused();
                ImGui::BeginDisabled(!canPlay);
                if (ImGui::Button(SelectDebugText(language, "鳴らす###Play", "Play"))) {
                    // 前の試しを止めて、この音で声を作り直す
                    StopPreview();
                    if (std::shared_ptr<const SoundClip> clip = cacheEntry->m_sound.lock(); clip != nullptr && m_preview.Initialize(*m_audioSystem, std::move(clip), AudioBus::Effects)) {
                        m_preview.Play();
                        m_previewRoot = m_selection->m_root;
                        m_previewPath = entry.m_relativePath;
                    }
                }
                ImGui::EndDisabled();
                if (m_audioSystem->IsPaused()) {
                    SetTooltipEvenIfDisabled(SelectDebugText(language, "停止と一時停止の間は鳴らない（▷ で再生してから鳴らす）", "Not played while stopped or paused (press Play first)"));
                }
            }
        }
        // 試しに読んだ物の状態（ボタンの行の下。済んで読めた物の中身は、上のキャッシュの行に出る）
        if (isTryLoaded) {
            const PreloadHandle& handle = m_tryLoad->m_handle;
            if (!handle.IsComplete()) {
                const PreloadProgress progress = handle.GetProgress();
                ImGui::Text("%s (%u / %u)", SelectDebugText(language, "試しに読んでいる", "Loading for a test"), progress.m_completedCount, progress.m_totalCount);
            }
            else if (handle.GetFailedCount() > 0) {
                ImGui::TextColored(kWarningColor, "%s", SelectDebugText(language, "読めなかった（ログの窓に Error の行がある）", "Could not load it (see the Error line in the log window)"));
            }
            else {
                ImGui::TextDisabled("%s", SelectDebugText(language, "試しに読んだ物を、この窓が持っている（別の物を選ぶか「手放す」で手放す）", "This window holds the test load (released when another item is selected, or with Release)"));
            }
        }
        if (shouldReleaseTryLoad) {
            ReleaseTryLoad();
        }
    }

    void ProjectPanel::ShowTextPreview(const Root& root, const ProjectFileEntry& entry, DebugLanguage language) {
        // 読むのは、選んだときと「更新」のときだけ（毎フレームは読まない）
        if (!m_textPreview || !IsSelected(m_textPreview->m_root, m_textPreview->m_relativePath)) {
            m_textPreview = TextPreview{ m_selection->m_root, entry.m_relativePath, ReadProjectTextPreview(root.m_desc.m_sourceDirectory / entry.m_relativePath) };
        }
        ProjectTextPreview& preview = m_textPreview->m_preview;
        ImGui::SeparatorText(SelectDebugText(language, "中身（読むだけ）", "Contents (read-only)"));
        if (!preview.m_isReadable) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "読めなかった（開けない）", "Could not open the file"));
            return;
        }
        if (preview.m_isBinary) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "文字のファイルではない（0 のバイトがある）", "Not a text file (it contains a zero byte)"));
            return;
        }
        if (preview.m_isTruncated) {
            const std::string note = std::format("{} {} {}", SelectDebugText(language, "先頭の", "Only the first"), FormatBytes(kProjectTextPreviewBytes), SelectDebugText(language, "だけを出す", "are shown"));
            ImGui::TextDisabled("%s", note.c_str());
        }
        if (preview.m_isCp932) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "UTF-8 ではないので、cp932 として読んだ", "Not UTF-8; read as cp932"));
        }
        // 読むだけの欄（選んでコピーできる）。ImGui は ReadOnly の欄の中身を書き換えず、毎フレーム元の文字を読む（大きさは、文字列の終わりの NUL まで）。
        // ID は選んだ物ごとに分ける（前に選んだ物のスクロールの位置を引き継がない）
        const float height = std::max(ImGui::GetContentRegionAvail().y, ImGui::GetTextLineHeightWithSpacing() * kTextPreviewMinLines);
        ImGui::PushID(static_cast<int>(m_selection->m_root));
        ImGui::PushID(MakeHashId(PathToUtf8(entry.m_relativePath)));
        ImGui::InputTextMultiline("##Text", preview.m_text.data(), preview.m_text.size() + 1, ImVec2(-FLT_MIN, height), ImGuiInputTextFlags_ReadOnly);
        ImGui::PopID();
        ImGui::PopID();
    }

    void ProjectPanel::ClearSceneItems() {
        m_sceneItems.clear();
        m_selectedSceneItem.reset();
        m_pendingSceneSwitch.reset();
    }

    void ProjectPanel::AddSceneItem(ProjectSceneItem item) {
        // C++ のクラスの項目は、Scene のファイルの項目より前に入れる（番号が変わるので、選んでいた物と確かめの窓の予約は外す）
        const auto firstFile = std::find_if(m_sceneItems.begin(), m_sceneItems.end(), [](const ProjectSceneItem& other) { return other.m_isSceneFile; });
        if (firstFile != m_sceneItems.end()) {
            m_selectedSceneItem.reset();
            m_pendingSceneSwitch.reset();
        }
        m_sceneItems.insert(firstFile, std::move(item));
    }

    void ProjectPanel::SetSceneFileOpener(std::function<void(const std::filesystem::path&)> openSceneFile, std::function<bool()> canSwitch) {
        m_openSceneFile = std::move(openSceneFile);
        m_canOpenSceneFile = std::move(canSwitch);
        RebuildSceneFileItems();
    }

    void ProjectPanel::SetSceneFileActions(std::function<bool()> saveCurrentScene, std::function<void()> createSceneFile) {
        m_saveCurrentScene = std::move(saveCurrentScene);
        m_createSceneFile = std::move(createSceneFile);
    }

    void ProjectPanel::RevealScenesFolder() {
        m_isEnabled = true;
        m_isRevealScenesPending = true;
    }

    void ProjectPanel::RebuildSceneFileItems() {
        // 番号が変わるので、選んでいた物と確かめの窓の予約は、Scene のファイルの項目なら外す
        const auto isFileIndex = [this](const std::optional<std::size_t>& index) { return index && (*index >= m_sceneItems.size() || m_sceneItems[*index].m_isSceneFile); };
        if (isFileIndex(m_selectedSceneItem)) {
            m_selectedSceneItem.reset();
        }
        if (isFileIndex(m_pendingSceneSwitch)) {
            m_pendingSceneSwitch.reset();
        }
        std::erase_if(m_sceneItems, [](const ProjectSceneItem& item) { return item.m_isSceneFile; });
        if (!m_openSceneFile) {
            return;
        }
        const auto gameAssets = std::find_if(m_roots.begin(), m_roots.end(), [](const Root& root) { return root.m_desc.m_kind == ProjectRootKind::GameAssets; });
        if (gameAssets == m_roots.end()) {
            return;
        }
        constexpr std::wstring_view kSceneFileSuffix = L".scene.json";
        std::vector<std::filesystem::path> paths;
        for (const ProjectFileEntry& entry : gameAssets->m_tree.m_entries) {
            const std::filesystem::path& relative = entry.m_relativePath;
            const std::wstring name = relative.filename().wstring();
            const bool isInScenes = relative.has_parent_path() && relative.parent_path() == std::filesystem::path(L"Scenes");
            if (isInScenes && name.size() > kSceneFileSuffix.size() && name.ends_with(kSceneFileSuffix)) {
                paths.push_back(relative);
            }
        }
        std::ranges::sort(paths);
        for (const std::filesystem::path& path : paths) {
            ProjectSceneItem item;
            item.m_name = WideToUtf8(path.filename().wstring());
            item.m_switchTo = [this, path] { m_openSceneFile(path); };
            item.m_canSwitch = m_canOpenSceneFile;
            item.m_isSceneFile = true;
            m_sceneItems.push_back(std::move(item));
        }
    }

    void ProjectPanel::ShowSceneRoot(DebugLanguage language) {
        std::vector<std::size_t> shownItems;
        for (std::size_t index = 0; index < m_sceneItems.size(); ++index) {
            if (HasTextIgnoringCase(m_sceneItems[index].m_name, m_appliedFilter)) {
                shownItems.push_back(index);
            }
        }
        if (shownItems.empty()) {
            return;
        }
        // 絞り込みの間は開いて見せる
        if (!m_appliedFilter.empty()) {
            ImGui::SetNextItemOpen(true);
        }
        constexpr ImGuiTreeNodeFlags kRootFlags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
        const bool hasSceneFiles = std::ranges::any_of(m_sceneItems, [](const ProjectSceneItem& item) { return item.m_isSceneFile; });
        const char* const rootLabel = hasSceneFiles ? SelectDebugText(language, "場面（C++ のクラスと Scene のファイル）", "Scenes (C++ classes and scene files)")
                                                    : SelectDebugText(language, "場面（C++ のクラス）", "Scenes (C++ classes)");
        if (!ImGui::TreeNodeEx("Root", kRootFlags, "%s", rootLabel)) {
            return;
        }
        const auto showItem = [this, language](std::size_t index) {
            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
            if (m_selectedSceneItem == index) {
                flags |= ImGuiTreeNodeFlags_Selected;
            }
            // ID は項目の番号（ptr_id の形。名前は ID にしない）
            ImGui::TreeNodeEx(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(index + 1)), flags, "%s", m_sceneItems[index].m_name.c_str());
            if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
                m_selectedSceneItem = index;
                m_selection.reset();
            }
            // ダブルクリックで、その場面に切り替える。右クリックで、切り替える・定義のファイルを開く（レーン J）
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                RequestSceneSwitch(index);
            }
            if (ImGui::BeginPopupContextItem()) {
                m_selectedSceneItem = index;
                m_selection.reset();
                const ProjectSceneItem& item = m_sceneItems[index];
                const bool canSwitch = item.m_switchTo && (!item.m_canSwitch || item.m_canSwitch());
                if (ImGui::MenuItem(SelectDebugText(language, "この場面に切り替える###Switch to scene", "Switch to scene"), nullptr, false, canSwitch)) {
                    RequestSceneSwitch(index);
                }
                const std::filesystem::path definition = MakeSceneDefinitionPath(item);
                std::error_code error;
                const bool hasDefinition = !definition.empty() && std::filesystem::is_regular_file(definition, error) && !error;
                if (ImGui::MenuItem(SelectDebugText(language, "定義のファイルを開く###Open definition", "Open definition"), nullptr, false, hasDefinition)) {
                    if (const std::optional<std::size_t> editor = ResolveDefaultCodeEditor()) {
                        OpenInCodeEditor(*editor, definition);
                    }
                }
                ImGui::EndPopup();
            }
        };
        // 組の無い項目は並びの順に直下へ、組のある項目は、その組の最初の項目の所に 1 つの折りたためる枝にまとめる（FW12-SCN-001。撮影・テスト）
        std::vector<std::string_view> shownGroups;
        for (const std::size_t index : shownItems) {
            const ProjectSceneItem& item = m_sceneItems[index];
            if (item.m_groupLabel.empty()) {
                showItem(index);
                continue;
            }
            if (std::ranges::find(shownGroups, std::string_view(item.m_groupLabel)) != shownGroups.end()) {
                continue;
            }
            shownGroups.push_back(item.m_groupLabel);
            // 絞り込みの間は開いて見せる
            if (!m_appliedFilter.empty()) {
                ImGui::SetNextItemOpen(true);
            }
            ImGuiTreeNodeFlags groupFlags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
            if (item.m_isGroupOpenByDefault) {
                groupFlags |= ImGuiTreeNodeFlags_DefaultOpen;
            }
            // ID は組の英語の名前（言語を切り替えても開き方を保つ）
            const std::string label = std::format("{}###Group {}", SelectDebugText(language, item.m_groupLabel.c_str(), item.m_groupLabelEnglish.c_str()), item.m_groupLabelEnglish);
            if (!ImGui::TreeNodeEx(label.c_str(), groupFlags)) {
                continue;
            }
            for (const std::size_t member : shownItems) {
                if (m_sceneItems[member].m_groupLabel == item.m_groupLabel) {
                    showItem(member);
                }
            }
            ImGui::TreePop();
        }
        ImGui::TreePop();
    }

    void ProjectPanel::ShowSceneDetails(DebugLanguage language) {
        if (!m_selectedSceneItem || *m_selectedSceneItem >= m_sceneItems.size()) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "左の木で、ファイルかフォルダを選ぶ", "Select a file or folder in the tree"));
            return;
        }
        const ProjectSceneItem& item = m_sceneItems[*m_selectedSceneItem];
        ImGui::TextUnformatted(item.m_name.c_str());
        ImGui::Separator();
        if (item.m_isSceneFile) {
            ImGui::Text("%s: %s", SelectDebugText(language, "種類", "Kind"), SelectDebugText(language, "場面（Scene のファイル）", "Scene (scene file)"));
            ImGui::TextWrapped("%s", SelectDebugText(language, "Assets/Scenes/ の Scene のファイル。切り替えると、ファイルの資産を裏で読んでから切り替わる。", "A scene file in Assets/Scenes/. Switching loads its assets in the background first."));
        }
        else {
            ImGui::Text("%s: %s", SelectDebugText(language, "種類", "Kind"), SelectDebugText(language, "場面（C++ のクラス）", "Scene (C++ class)"));
            ImGui::TextWrapped("%s", SelectDebugText(language, "場面は C++ のクラスで、ファイルではない。", "A scene is a C++ class, not a file."));
        }
        if (!item.m_definitionPath.empty()) {
            ImGui::Text("%s: %s", SelectDebugText(language, "定義", "Defined in"), item.m_definitionPath.c_str());
        }
        ImGui::Spacing();
        // 切り替えは次のフレームの頭（SceneManager の予約）。前の予約が残っている間は押せない
        const bool canSwitch = item.m_switchTo && (!item.m_canSwitch || item.m_canSwitch());
        ImGui::BeginDisabled(!canSwitch);
        if (ImGui::Button(SelectDebugText(language, "この場面に切り替える###Switch to scene", "Switch to scene"))) {
            RequestSceneSwitch(*m_selectedSceneItem);
        }
        ImGui::EndDisabled();
        SetTooltipEvenIfDisabled(canSwitch ? SelectDebugText(language, "次のフレームで切り替える。停止の間は、読んで OnStart まで進めて止まる（▷ で動き出す）。再生の間に切り替えても、□ を押すと ▷ の時の場面に戻る",
                                                 "Switches in the next frame. While stopped, the scene is loaded and started, then waits (press Play). While playing, Stop still returns to the scene from when Play was pressed")
                                           : SelectDebugText(language, "前の切り替えの予約が済むまで押せない", "Wait until the previous scene switch is done"));
    }

    void ProjectPanel::HandleTreeItemInput(std::size_t rootIndex, std::size_t entryIndex, DebugLanguage language) {
        const ProjectFileEntry& entry = m_roots[rootIndex].m_tree.m_entries[entryIndex];
        // ダブルクリックで開く（フォルダの開閉は、木の行の OpenOnDoubleClick がする）
        if (entry.m_kind != ProjectFileKind::Folder && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            OpenEntry(m_roots[rootIndex], entry);
        }
        // 右クリックで、その行を選んでメニューを出す（ID は直前の木の行の物。兄弟の行と重ならない）
        if (ImGui::BeginPopupContextItem()) {
            m_selection = Selection{ rootIndex, entryIndex };
            m_selectedSceneItem.reset();
            ShowFileContextMenu(rootIndex, entryIndex, language);
            ImGui::EndPopup();
        }
    }

    void ProjectPanel::ShowFileContextMenu(std::size_t rootIndex, std::size_t entryIndex, DebugLanguage language) {
        // 「更新」などで木が変わった後に、古い番号で呼ばれても読み外さない
        if (rootIndex >= m_roots.size() || entryIndex >= m_roots[rootIndex].m_tree.m_entries.size()) {
            ImGui::CloseCurrentPopup();
            return;
        }
        const Root& root = m_roots[rootIndex];
        const ProjectFileEntry& entry = root.m_tree.m_entries[entryIndex];
        const bool isFolder = entry.m_kind == ProjectFileKind::Folder;
        const std::filesystem::path absolutePath = (root.m_desc.m_sourceDirectory / entry.m_relativePath).lexically_normal();
        const ProjectOpenTarget target = isFolder ? ProjectOpenTarget::None : ClassifyProjectOpenTarget(entry.m_relativePath);
        // コードとシェーダーと文字（と、文字として読めるほかの物）は、エディターで開ける。エディターを探すのは、ここで初めて要ったとき
        const bool canOpenInEditor = !isFolder && (target == ProjectOpenTarget::CodeEditor || IsProjectTextPreviewable(entry.m_relativePath));
        // 作る → Scene（Game の資産の根だけ。書く先は、どこで押しても Assets/Scenes/。エンジン化の E2 ⑤）
        if (root.m_desc.m_kind == ProjectRootKind::GameAssets) {
            ShowCreateMenu(language);
        }
        if (canOpenInEditor) {
            const std::vector<CodeEditor>& editors = GetCodeEditors();
            const std::optional<std::size_t> defaultEditor = ResolveDefaultCodeEditor();
            // エディターの名前が入るラベルは、英語の側にも ### を付けて、ID を名前で変えない（FW12-DBG-002 の、見える文字が変わる部品の扱い）
            const std::string openLabel = defaultEditor ? std::format("{}{}{}###Open", SelectDebugText(language, "開く（", "Open ("), editors[*defaultEditor].m_displayName,
                                                              SelectDebugText(language, "）", ")"))
                                                        : std::string(SelectDebugText(language, "開く（エディターが見つからない）###Open", "Open (no editor found)###Open"));
            if (ImGui::MenuItem(openLabel.c_str(), nullptr, false, defaultEditor.has_value())) {
                OpenInCodeEditor(*defaultEditor, absolutePath);
            }
            if (ImGui::BeginMenu(SelectDebugText(language, "エディターで開く###Open with", "Open with"), !editors.empty())) {
                for (std::size_t index = 0; index < editors.size(); ++index) {
                    const std::string label = std::format("{}###{}", editors[index].m_displayName, editors[index].m_id);
                    if (ImGui::MenuItem(label.c_str())) {
                        OpenInCodeEditor(index, absolutePath);
                    }
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(SelectDebugText(language, "既定のエディターにする###Default editor", "Default editor"), !editors.empty())) {
                // 自動（一番新しい Visual Studio、無ければ VS Code、無ければメモ帳）と、見つけた物。選んだ物は settings.json に残る（終わるときの保存）
                const std::optional<std::size_t> chosen = ResolveCodeEditorSetting(editors, m_codeEditorSetting);
                const bool isAuto = m_codeEditorSetting.empty() || (m_codeEditorSetting.size() == kCodeEditorAuto.size() && HasTextIgnoringCase(m_codeEditorSetting, kCodeEditorAuto));
                const std::string autoLabel = std::format("{}{}{}###auto", SelectDebugText(language, "自動（", "Automatic ("), editors.front().m_displayName, SelectDebugText(language, "）", ")"));
                if (ImGui::MenuItem(autoLabel.c_str(), nullptr, isAuto)) {
                    m_codeEditorSetting = std::string(kCodeEditorAuto);
                    m_hasWarnedCodeEditorSetting = false;
                }
                for (std::size_t index = 0; index < editors.size(); ++index) {
                    const std::string label = std::format("{}###{}", editors[index].m_displayName, editors[index].m_id);
                    if (ImGui::MenuItem(label.c_str(), nullptr, !isAuto && chosen == index)) {
                        m_codeEditorSetting = editors[index].m_id;
                        m_hasWarnedCodeEditorSetting = false;
                    }
                }
                ImGui::EndMenu();
            }
        }
        // テクスチャ・音・形・モーションは、OS の既定のアプリ（関連付けが無ければ「アプリを選ぶ」の窓）
        if (target == ProjectOpenTarget::Shell) {
            if (ImGui::MenuItem(SelectDebugText(language, "Windows のアプリで開く###Open in Windows app", "Open in Windows app"))) {
                static_cast<void>(TryOpenWithShell(absolutePath));
            }
        }
        if (entry.m_kind == ProjectFileKind::ShaderSource) {
            if (ImGui::MenuItem(SelectDebugText(language, "シェーダーを読み直す###Reload shaders", "Reload shaders"), "F5")) {
                m_isShaderReloadRequested = true;
            }
        }
        if (const std::optional<std::size_t> sceneItem = FindSceneItemForFile(root, entry)) {
            const ProjectSceneItem& item = m_sceneItems[*sceneItem];
            const bool canSwitch = item.m_switchTo && (!item.m_canSwitch || item.m_canSwitch());
            const std::string label =
                std::format("{}{}{}###Switch to scene", SelectDebugText(language, "この場面に切り替える（", "Switch to scene ("), item.m_name, SelectDebugText(language, "）", ")"));
            if (ImGui::MenuItem(label.c_str(), nullptr, false, canSwitch)) {
                RequestSceneSwitch(*sceneItem);
            }
        }
        if (canOpenInEditor || target == ProjectOpenTarget::Shell || entry.m_kind == ProjectFileKind::ShaderSource) {
            ImGui::Separator();
        }
        // 場所を開く（ファイルは入っているフォルダ、フォルダはそのフォルダ）と、パスをコピー（根からの相対パス。/ 区切り。Load* に渡す形。.hlsl は ShaderDesc に書く形）
        if (ImGui::MenuItem(SelectDebugText(language, "エクスプローラーで場所を開く###Reveal in Explorer", "Reveal in Explorer"))) {
            static_cast<void>(TryOpenFolderInShell(isFolder ? absolutePath : absolutePath.parent_path()));
        }
        if (ImGui::MenuItem(SelectDebugText(language, "パスをコピー###Copy path", "Copy path"), nullptr, false, !entry.m_relativePath.empty())) {
            const std::string copyText = MakeCopyText(root.m_desc, entry);
            ImGui::SetClipboardText(copyText.c_str());
        }
        ImGui::SetItemTooltip("%s", SelectDebugText(language, "根からの相対パス（/ 区切り。Load* に書く形）。.hlsl は ShaderDesc に書く形（Game の物は Assets/Shaders から、Engine の物は EngineAssets/Shaders/<名前>）", "The path relative to the root (with /; the form for Load*). For .hlsl, the form for ShaderDesc (Game: from Assets/Shaders; Engine: EngineAssets/Shaders/<name>)"));
        if (ImGui::MenuItem(SelectDebugText(language, "絶対パスをコピー###Copy absolute path", "Copy absolute path"))) {
            const std::string absoluteText = PathToUtf8(absolutePath);
            ImGui::SetClipboardText(absoluteText.c_str());
        }
    }

    void ProjectPanel::ShowCreateMenu(DebugLanguage language) {
        // 書く先は、どこで押しても種類ごとの決まったフォルダ（Scene は Assets/Scenes/、Material は Assets/Materials/。作った物の名前の計画の問 6 の A）。
        // 書くのは SceneFileCommands（この窓は書かない）
        if (!m_createSceneFile && !m_createMaterialFile && !m_createComponentFile) {
            return;
        }
        if (ImGui::BeginMenu(SelectDebugText(language, "作る###Create", "Create"))) {
            if (m_createSceneFile && ImGui::MenuItem(SelectDebugText(language, "Scene###Scene", "Scene"))) {
                m_createSceneFile();
            }
            if (m_createMaterialFile) {
                const bool canCreate = !m_canCreateMaterialFile || m_canCreateMaterialFile();
                if (ImGui::MenuItem(SelectDebugText(language, "Material###Material", "Material"), nullptr, false, canCreate)) {
                    m_createMaterialFile();
                }
                SetTooltipEvenIfDisabled(canCreate ? SelectDebugText(language, "名前を打って、Assets/Materials/ に既定の Material（Pbr、白、金属 0、粗さ 0.5）を作る",
                                                         "Type a name to create a default material (Pbr, white, metallic 0, roughness 0.5) in Assets/Materials/")
                                                   : SelectDebugText(language, "停止の間だけ作れる（再生の間に読んだ Material は、止めた時に戻せない）",
                                                         "Available only while stopped (a material loaded while playing cannot be restored on Stop)"));
            }
            // C++ の Component（Source の決まったフォルダに雛形を書き、Game の .vcxproj に足す。ビルドはしない。C4）
            if (m_createComponentFile) {
                const bool canCreate = !m_canCreateComponentFile || m_canCreateComponentFile();
                if (ImGui::MenuItem(SelectDebugText(language, "C++ の Component###CppComponent", "C++ component###CppComponent"), nullptr, false, canCreate)) {
                    m_createComponentFile();
                }
                SetTooltipEvenIfDisabled(canCreate ? SelectDebugText(language, "名前を打って、Component の雛形の .cpp を書き、Game のプロジェクトに足す（ビルドし直すと「Component を足す」に出る）",
                                                         "Type a name to write a component template .cpp and add it to the Game project (rebuild to list it in Add Component)")
                                                   : SelectDebugText(language, "コードのフォルダか Game のプロジェクトのファイルが見つからない",
                                                         "The code folder or the Game project file was not found"));
            }
            ImGui::EndMenu();
        }
    }

    void ProjectPanel::ShowTreeBackgroundMenu(DebugLanguage language) {
        // 木の枠は全部の根を縦に並べるので、何も無い所は Game の資産の根（Assets）の操作と読む（ほかの根には作らない。計画の問 5 の A）
        const auto gameAssets = std::find_if(m_roots.begin(), m_roots.end(), [](const Root& root) { return root.m_desc.m_kind == ProjectRootKind::GameAssets; });
        if (gameAssets == m_roots.end()) {
            return;
        }
        if (!ImGui::BeginPopupContextWindow("##ProjectTreeBackground", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
            return;
        }
        ShowCreateMenu(language);
        if (ImGui::MenuItem(SelectDebugText(language, "更新###Refresh", "Refresh"))) {
            RequestRescan(); // 木を出している途中なので、次のフレームに調べ直す
        }
        if (ImGui::MenuItem(SelectDebugText(language, "エクスプローラーで開く（Assets）###Reveal in Explorer", "Reveal Assets in Explorer"), nullptr, false, !gameAssets->m_tree.m_isRootMissing)) {
            static_cast<void>(TryOpenFolderInShell(gameAssets->m_desc.m_sourceDirectory.lexically_normal()));
        }
        ImGui::EndPopup();
    }

    void ProjectPanel::SetUnsavedMaterialAssets(const std::vector<std::filesystem::path>& paths) {
        m_unsavedMaterialKeys.clear();
        for (const std::filesystem::path& path : paths) {
            if (std::filesystem::path::string_type key = MakeCacheKey(path); !key.empty()) {
                m_unsavedMaterialKeys.push_back(std::move(key));
            }
        }
    }

    void ProjectPanel::SelectGameAsset(const std::filesystem::path& relativePath) {
        m_pendingAssetSelect = relativePath;
        m_hasScanned = false; // 作ったばかりのファイルは、調べ直すまで木に無い
        if (IsMaterialAssetFile(relativePath)) {
            m_materialSelected = relativePath; // 窓を出していなくても、インスペクターには出す（M1）
        }
    }

    void ProjectPanel::ApplyPendingAssetSelect() {
        const std::optional<std::filesystem::path> wanted = std::exchange(m_pendingAssetSelect, std::nullopt);
        if (!wanted) {
            return;
        }
        for (std::size_t rootIndex = 0; rootIndex < m_roots.size(); ++rootIndex) {
            if (m_roots[rootIndex].m_desc.m_kind != ProjectRootKind::GameAssets) {
                continue;
            }
            const ProjectFileTree& tree = m_roots[rootIndex].m_tree;
            const std::optional<std::size_t> found = FindProjectFileEntry(tree, *wanted);
            if (!found) {
                continue;
            }
            m_selection = Selection{ rootIndex, *found };
            m_selectedSceneItem.reset();
            m_revealFileRoot = rootIndex;
            m_revealFileEntry = *found;
            m_revealFileAncestors.clear();
            for (std::size_t parent = tree.m_entries[*found].m_parent; parent != kProjectNoParent && parent < tree.m_entries.size(); parent = tree.m_entries[parent].m_parent) {
                m_revealFileAncestors.push_back(parent);
            }
            return;
        }
    }

    void ProjectPanel::OpenEntry(const Root& root, const ProjectFileEntry& entry) {
        // Game の資産の .prefab.json は、プレハブの編集の場面を開く（エンジン化の E2 ⑥）
        if (root.m_desc.m_kind == ProjectRootKind::GameAssets && m_openPrefab && entry.m_relativePath.filename().wstring().ends_with(L".prefab.json")) {
            m_openPrefab(entry.m_relativePath);
            return;
        }
        // Game の資産の Scenes の .scene.json は、外のエディターで開く代わりに場面を切り替える（右クリックの「エディターで開く」は残す。エンジン化の E2 ⑤）
        if (root.m_desc.m_kind == ProjectRootKind::GameAssets) {
            for (std::size_t index = 0; index < m_sceneItems.size(); ++index) {
                if (m_sceneItems[index].m_isSceneFile && entry.m_relativePath.parent_path() == std::filesystem::path(L"Scenes") &&
                    m_sceneItems[index].m_name == WideToUtf8(entry.m_relativePath.filename().wstring())) {
                    RequestSceneSwitch(index);
                    return;
                }
            }
        }
        const std::filesystem::path absolutePath = (root.m_desc.m_sourceDirectory / entry.m_relativePath).lexically_normal();
        const ProjectOpenTarget target = ClassifyProjectOpenTarget(entry.m_relativePath);
        if (target == ProjectOpenTarget::Shell) {
            static_cast<void>(TryOpenWithShell(absolutePath));
            return;
        }
        // コードとシェーダーと文字と、文字として読めるほかの物（セーブの予備の .bak など）はエディター。ほかの物（.cso・.bin・実行できる物）は開かない
        if (target == ProjectOpenTarget::CodeEditor || IsProjectTextPreviewable(entry.m_relativePath)) {
            if (const std::optional<std::size_t> editor = ResolveDefaultCodeEditor()) {
                OpenInCodeEditor(*editor, absolutePath);
            }
        }
    }

    const std::vector<CodeEditor>& ProjectPanel::GetCodeEditors() {
        if (!m_codeEditors) {
            m_codeEditors = FindCodeEditors();
            if (m_codeEditors->empty()) {
                ENGINE_LOG_WARN("No code editor was found (Visual Studio, Visual Studio Code or Notepad).");
            }
        }
        return *m_codeEditors;
    }

    void ProjectPanel::OpenInDefaultCodeEditor(const std::filesystem::path& file) {
        if (const std::optional<std::size_t> editor = ResolveDefaultCodeEditor()) {
            OpenInCodeEditor(*editor, file);
            return;
        }
        ENGINE_LOG_WARN(std::format("failed: no code editor was found to open {}.", PathToUtf8(file)));
    }

    std::optional<std::size_t> ProjectPanel::ResolveDefaultCodeEditor() {
        const std::vector<CodeEditor>& editors = GetCodeEditors();
        if (editors.empty()) {
            return std::nullopt;
        }
        if (const std::optional<std::size_t> index = ResolveCodeEditorSetting(editors, m_codeEditorSetting)) {
            return index;
        }
        if (!m_hasWarnedCodeEditorSetting) {
            ENGINE_LOG_WARN(std::format("settings: debug.codeEditor '{}' was not found and '{}' is used.", m_codeEditorSetting, editors.front().m_id));
            m_hasWarnedCodeEditorSetting = true;
        }
        return 0;
    }

    void ProjectPanel::OpenInCodeEditor(std::size_t editorIndex, const std::filesystem::path& file) {
        const std::vector<CodeEditor>& editors = GetCodeEditors();
        if (editorIndex < editors.size()) {
            static_cast<void>(TryOpenInCodeEditor(editors[editorIndex], file));
        }
    }

    std::optional<std::size_t> ProjectPanel::FindSceneItemForFile(const Root& root, const ProjectFileEntry& entry) const {
        if (root.m_desc.m_kind != ProjectRootKind::Source || entry.m_kind != ProjectFileKind::Code || m_sceneItems.empty()) {
            return std::nullopt;
        }
        // 項目の定義のパスは、リポジトリからの / 区切りの相対パス（"Source/Game/Scenes/DemoScene.h"）。窓に出すパス（根の名前 + 相対パス）と、拡張子を除いて比べる
        const std::string shownPath = MakeShownPath(root.m_desc, entry);
        const std::string_view shownStem = RemoveExtension(shownPath);
        for (std::size_t index = 0; index < m_sceneItems.size(); ++index) {
            if (!m_sceneItems[index].m_definitionPath.empty() && RemoveExtension(m_sceneItems[index].m_definitionPath) == shownStem) {
                return index;
            }
        }
        return std::nullopt;
    }

    std::filesystem::path ProjectPanel::MakeSceneDefinitionPath(const ProjectSceneItem& item) const {
        if (item.m_definitionPath.empty()) {
            return {};
        }
        const auto source = std::find_if(m_roots.begin(), m_roots.end(), [](const Root& root) { return root.m_desc.m_kind == ProjectRootKind::Source; });
        const std::optional<std::filesystem::path> relative = TryUtf8ToPath(item.m_definitionPath);
        if (source == m_roots.end() || !relative) {
            return {};
        }
        return (source->m_desc.m_sourceDirectory.parent_path() / *relative).lexically_normal();
    }

    void ProjectPanel::RequestSceneSwitch(std::size_t itemIndex) {
        if (itemIndex >= m_sceneItems.size()) {
            return;
        }
        const ProjectSceneItem& item = m_sceneItems[itemIndex];
        if (!item.m_switchTo || (item.m_canSwitch && !item.m_canSwitch())) {
            return;
        }
        // 停止の間に Debug で場面を変えていたら、消えることを知らせて確かめる（場面はファイルに保存できない。保存はエンジン化の計画（レーン X）で決める）
        if (m_sceneContext.m_hasUnsavedSceneEdits) {
            m_pendingSceneSwitch = itemIndex;
            m_shouldOpenSceneSwitchConfirm = true;
            return;
        }
        item.m_switchTo();
    }

    void ProjectPanel::ShowSceneSwitchConfirm(DebugLanguage language) {
        // 確かめの窓の ID（### の後ろだけが ID になるので、題名を言語で替えても同じ窓）
        constexpr const char* popupId = "###SceneSwitchConfirm";
        if (m_shouldOpenSceneSwitchConfirm) {
            ImGui::OpenPopup(popupId);
            m_shouldOpenSceneSwitchConfirm = false;
        }
        // 画面の真ん中に出す
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (!ImGui::BeginPopupModal(SelectDebugText(language, "場面を切り替える###SceneSwitchConfirm", "Switch scene###SceneSwitchConfirm"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        // 待っている間に項目が消えた（Game の OnFinalize）ら閉じる
        if (!m_pendingSceneSwitch || *m_pendingSceneSwitch >= m_sceneItems.size()) {
            m_pendingSceneSwitch.reset();
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        const ProjectSceneItem& item = m_sceneItems[*m_pendingSceneSwitch];
        ImGui::Text("%s: %s", SelectDebugText(language, "切り替える先", "Switch to"), item.m_name.c_str());
        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * kConfirmWrapInFonts);
        ImGui::TextUnformatted(SelectDebugText(language,
            "この場面に、Debug から変えて保存していない値（インスペクター、ギズモ、場面に置いた物）がある。切り替えると消える。保存しますか。",
            "This scene has unsaved changes made from Debug (inspector, gizmo, placed objects). They are lost when you switch. Save them?"));
        if (!m_sceneContext.m_canSaveScene) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "（C++ の場面と名前の無い場面は、ここでは保存できない。ファイル > 名前を付けて保存を使う）",
                                          "(C++ scenes and unnamed scenes cannot be saved here. Use File > Save as)"));
        }
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        const bool canSwitch = item.m_switchTo && (!item.m_canSwitch || item.m_canSwitch());
        const bool canSave = canSwitch && m_sceneContext.m_canSaveScene && m_saveCurrentScene;
        ImGui::BeginDisabled(!canSave);
        const bool isSavePressed = ImGui::Button(SelectDebugText(language, "保存して切り替える###Save and switch", "Save and switch"));
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!canSwitch);
        const bool isSwitchPressed = ImGui::Button(SelectDebugText(language, "保存しないで切り替える（Enter）###Switch (Enter)", "Switch without saving (Enter)###Switch (Enter)")) ||
            (canSwitch && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)));
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool isCancelPressed = ImGui::Button(SelectDebugText(language, "やめる（Esc）###Cancel (Esc)", "Cancel (Esc)")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        const bool isSaved = isSavePressed && canSave && m_saveCurrentScene();
        if ((isSwitchPressed && canSwitch) || isSaved) {
            item.m_switchTo();
        }
        if (isSwitchPressed || isSaved || isCancelPressed) {
            m_pendingSceneSwitch.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    const AssetCacheEntry* ProjectPanel::FindCacheEntry(const Root& root, const ProjectFileEntry& entry, const std::vector<AssetCacheEntry>& cacheEntries,
        const CacheIndex& cacheIndex) const {
        if (root.m_desc.m_kind != ProjectRootKind::GameAssets || entry.m_kind == ProjectFileKind::Folder || entry.m_relativePath.empty()) {
            return nullptr;
        }
        const std::filesystem::path::string_type key = MakeCacheKey(entry.m_relativePath);
        const auto found = key.empty() ? cacheIndex.end() : cacheIndex.find(key);
        return found != cacheIndex.end() && found->second < cacheEntries.size() ? &cacheEntries[found->second] : nullptr;
    }

    bool ProjectPanel::IsSelected(std::size_t rootIndex, const std::filesystem::path& relativePath) const {
        if (!m_selection || m_selection->m_root != rootIndex || rootIndex >= m_roots.size()) {
            return false;
        }
        const std::vector<ProjectFileEntry>& entries = m_roots[rootIndex].m_tree.m_entries;
        return m_selection->m_entry < entries.size() && entries[m_selection->m_entry].m_relativePath == relativePath;
    }

    void ProjectPanel::StopPreview() {
        m_preview.Reset();
        m_previewPath.clear();
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
