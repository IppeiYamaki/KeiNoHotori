#include "Engine/DebugTools/ComponentFileCommands.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Engine/DebugTools/ComponentCodeTemplate.h"
#include "Engine/Scene/Reflection/TypeRegistry.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/FileWrite.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        /// @brief 名前の小窓と知らせの小窓の ImGui の ID。
        constexpr const char* kNamePromptId = "###ComponentFileNamePrompt";
        constexpr const char* kCreatedNoticeId = "###ComponentFileCreatedNotice";

        /// @brief 名前の欄の長さ（IsValidComponentTypeName の上限と同じ）。
        constexpr std::size_t kMaxNameLength = 64;

        [[nodiscard]] bool EqualsIgnoringAsciiCase(std::string_view a, std::string_view b) {
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char ca, char cb) {
                const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
                return lower(ca) == lower(cb);
            });
        }

        /// @brief .vcxproj の隣の .filters のパス。
        [[nodiscard]] std::filesystem::path MakeFiltersPath(const std::filesystem::path& projectFile) {
            std::filesystem::path path = projectFile;
            path += L".filters";
            return path;
        }

        /// @brief base からの相対パスを、sep 区切りの文字にする（base の外なら無し）。
        [[nodiscard]] std::optional<std::string> MakeRelativeText(const std::filesystem::path& path, const std::filesystem::path& base, char sep) {
            const std::filesystem::path relative = path.lexically_normal().lexically_relative(base.lexically_normal());
            if (relative.empty()) {
                return std::nullopt;
            }
            std::string text;
            for (const std::filesystem::path& part : relative) {
                const std::string name = PathToUtf8(part);
                if (name == ".." || name.empty()) {
                    return std::nullopt;
                }
                if (name == ".") {
                    continue;
                }
                if (!text.empty()) {
                    text.push_back(sep);
                }
                text += name;
            }
            if (text.empty()) {
                return std::nullopt;
            }
            return text;
        }

        /// @brief 分類の文字に使えるか（" と \ と改行を雛形に書かない。ASCII の英数字と _ だけ）。
        [[nodiscard]] bool IsValidCategory(std::string_view category) {
            return !category.empty() && std::all_of(category.begin(), category.end(), [](char c) {
                return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
            });
        }

        /// @brief 書いたファイルを消す（戻すとき。失敗しても続ける）。
        void RemoveWrittenFiles(const std::vector<std::filesystem::path>& paths) {
            for (const std::filesystem::path& path : paths) {
                std::error_code error;
                if (!std::filesystem::remove(path, error) && error) {
                    ENGINE_LOG_ERROR(std::format("failed: could not remove {} while rolling back ({}).", PathToUtf8(path), error.message()));
                }
            }
        }

        [[nodiscard]] bool WriteText(const std::filesystem::path& path, std::string_view text) {
            FileWriteError error;
            if (TryWriteFileAtomically(path, text, {}, &error)) {
                return true;
            }
            ENGINE_LOG_ERROR(std::format("failed: could not write {}: {}.", PathToUtf8(path), DescribeFileWriteError(error)));
            return false;
        }
    } // namespace

    ComponentFileCommands::ComponentFileCommands(Target target, Hooks hooks) : m_target(std::move(target)), m_hooks(std::move(hooks)) {}

    bool ComponentFileCommands::IsAvailable() const {
        if (m_target.m_codeDirectory.empty() || m_target.m_includeRoot.empty() || m_target.m_projectFile.empty() || !IsValidCategory(m_target.m_category)) {
            return false;
        }
        std::error_code error;
        return std::filesystem::is_directory(m_target.m_codeDirectory, error) && std::filesystem::is_regular_file(m_target.m_projectFile, error) &&
            std::filesystem::is_regular_file(MakeFiltersPath(m_target.m_projectFile), error);
    }

    void ComponentFileCommands::RequestCreate() {
        m_nameBuffer.clear();
        m_isSplit = false;
        m_isNameTaken = false;
        m_shouldOpenNamePrompt = true;
    }

    void ComponentFileCommands::Show(DebugLanguage language) {
        ShowNamePrompt(language);
        ShowCreatedNotice(language);
    }

    bool ComponentFileCommands::IsNameTaken(const std::string& name) const {
        if (!IsValidComponentTypeName(name)) {
            return false;
        }
        // ファイル（Windows のファイルの名前は、英字の大文字と小文字を区別しない）
        std::error_code error;
        for (const wchar_t* extension : { L".cpp", L".h" }) {
            std::filesystem::path path = m_target.m_codeDirectory / TryUtf8ToPath(name).value_or(std::filesystem::path());
            path += extension;
            if (std::filesystem::exists(path, error)) {
                return true;
            }
        }
        // 登録した型（ほかのフォルダの型と、Engine の型）
        for (const ComponentTypeRegistration* registration : TypeRegistry::GetComponents()) {
            if (registration == nullptr) {
                continue;
            }
            // 名前空間の付いた型（"Engine::MeshRenderer"）は、最後の名前でも比べる（同じ名前の型が 2 つあると、一覧で見分けにくい）
            const std::string_view typeName = registration->m_typeId.GetName();
            const std::size_t scope = typeName.rfind("::");
            const std::string_view shortName = scope == std::string_view::npos ? typeName : typeName.substr(scope + 2);
            if (EqualsIgnoringAsciiCase(typeName, name) || EqualsIgnoringAsciiCase(shortName, name)) {
                return true;
            }
        }
        // プロジェクトの項目（ファイルは無いが、項目だけ残っている時）
        const std::optional<std::string> folder = MakeRelativeText(m_target.m_codeDirectory, m_target.m_projectFile.parent_path(), '\\');
        const std::optional<std::string> project = TryReadFile(m_target.m_projectFile);
        if (folder && project) {
            for (const char* extension : { ".cpp", ".h" }) {
                if (ContainsProjectItem(*project, std::format("{}\\{}{}", *folder, name, extension))) {
                    return true;
                }
            }
        }
        return false;
    }

    ComponentFileCommands::CreateResult ComponentFileCommands::CreateComponentFiles(const std::string& name, bool isSplit) {
        if (!IsValidComponentTypeName(name)) {
            ENGINE_LOG_WARN(std::format("failed: '{}' cannot be a component type name (an uppercase letter first, then letters, digits and _; up to 64).", name));
            return CreateResult::InvalidName;
        }
        if (!IsAvailable()) {
            ENGINE_LOG_ERROR(std::format("failed: the component {} was not created because the code folder or the project file is missing ({}).", name, PathToUtf8(m_target.m_projectFile)));
            return CreateResult::Failed;
        }
        if (IsNameTaken(name)) {
            ENGINE_LOG_WARN(std::format("failed: the component {} was not created because a file, a project item or a registered type with that name exists.", name));
            return CreateResult::Exists;
        }

        // 足す文字を先に作る（足す場所が見つからなければ、何も書かない）
        const std::filesystem::path projectFile = m_target.m_projectFile;
        const std::filesystem::path filtersFile = MakeFiltersPath(projectFile);
        const std::optional<std::string> folder = MakeRelativeText(m_target.m_codeDirectory, projectFile.parent_path(), '\\');
        const std::optional<std::string> includeFolder = MakeRelativeText(m_target.m_codeDirectory, m_target.m_includeRoot, '/');
        const std::optional<std::string> projectText = TryReadFile(projectFile);
        const std::optional<std::string> filtersText = TryReadFile(filtersFile);
        if (!folder || !includeFolder || !projectText || !filtersText) {
            ENGINE_LOG_ERROR(std::format("failed: the component {} was not created because {} or its .filters could not be read, or the code folder is outside the project.", name, PathToUtf8(projectFile)));
            return CreateResult::Failed;
        }
        const std::string_view newline = projectText->find("\r\n") != std::string::npos ? std::string_view("\r\n") : std::string_view("\n");
        const std::string sourceItem = std::format("{}\\{}.cpp", *folder, name);
        const std::string headerItem = std::format("{}\\{}.h", *folder, name);
        std::optional<std::string> newProject = InsertProjectItem(*projectText, sourceItem, ProjectItemKind::Compile);
        std::optional<std::string> newFilters = InsertFilterItem(*filtersText, sourceItem, *folder, ProjectItemKind::Compile);
        if (isSplit && newProject && newFilters) {
            newProject = InsertProjectItem(*newProject, headerItem, ProjectItemKind::Include);
            newFilters = InsertFilterItem(*newFilters, headerItem, *folder, ProjectItemKind::Include);
        }
        if (!newProject || !newFilters) {
            ENGINE_LOG_ERROR(std::format("failed: the component {} was not created because no place to add it was found in {} or its .filters "
                                         "(it needs another item in {}).", name, PathToUtf8(projectFile), *folder));
            return CreateResult::Failed;
        }

        // 雛形の文字
        ComponentCodeNames names;
        names.m_typeName = name;
        names.m_category = m_target.m_category;
        names.m_headerInclude = std::format("{}/{}.h", *includeFolder, name);
        names.m_newline = newline;
        const std::filesystem::path baseName = TryUtf8ToPath(name).value_or(std::filesystem::path());
        std::filesystem::path sourcePath = m_target.m_codeDirectory / baseName;
        sourcePath += L".cpp";
        std::filesystem::path headerPath = m_target.m_codeDirectory / baseName;
        headerPath += L".h";

        // 書く: .cpp（と .h）→ .vcxproj → .filters。途中で書けなければ、それまでの物を戻す
        std::vector<std::filesystem::path> written;
        if (isSplit) {
            if (!WriteText(headerPath, MakeComponentHeaderText(names))) {
                return CreateResult::Failed;
            }
            written.push_back(headerPath);
        }
        if (!WriteText(sourcePath, isSplit ? MakeComponentSplitSourceText(names) : MakeComponentSingleSourceText(names))) {
            RemoveWrittenFiles(written);
            return CreateResult::Failed;
        }
        written.push_back(sourcePath);
        if (!WriteText(projectFile, *newProject)) {
            RemoveWrittenFiles(written);
            return CreateResult::Failed;
        }
        if (!WriteText(filtersFile, *newFilters)) {
            if (!WriteText(projectFile, *projectText)) {
                ENGINE_LOG_ERROR(std::format("failed: could not restore {}; remove the item {} by hand.", PathToUtf8(projectFile), sourceItem));
            }
            RemoveWrittenFiles(written);
            return CreateResult::Failed;
        }

        ENGINE_LOG_INFO(std::format("created the component {} ({}); rebuild to list it in Add Component.", name, PathToUtf8(sourcePath)));
        m_lastCreatedSource = sourcePath;
        m_lastCreatedName = name;
        if (m_hooks.m_onFilesWritten) {
            m_hooks.m_onFilesWritten();
        }
        if (m_hooks.m_openInEditor) {
            m_hooks.m_openInEditor(sourcePath);
        }
        return CreateResult::Created;
    }

    void ComponentFileCommands::ShowNamePrompt(DebugLanguage language) {
        if (m_shouldOpenNamePrompt) {
            ImGui::OpenPopup(kNamePromptId);
            m_shouldOpenNamePrompt = false;
        }
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        const char* title = SelectDebugText(language, "C++ の Component を作る###ComponentFileNamePrompt", "Create C++ component###ComponentFileNamePrompt");
        if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        const std::string folderText = MakeRelativeText(m_target.m_codeDirectory, m_target.m_includeRoot.parent_path(), '/').value_or(PathToUtf8(m_target.m_codeDirectory));
        ImGui::TextUnformatted(std::format("{}/<name>{}", folderText, m_isSplit ? ".h, .cpp" : ".cpp").c_str());
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        char buffer[kMaxNameLength + 1] = {};
        m_nameBuffer.copy(buffer, std::min(m_nameBuffer.size(), kMaxNameLength));
        if (ImGui::InputText(SelectDebugText(language, "名前###Name", "Name"), buffer, sizeof(buffer))) {
            m_nameBuffer = buffer;
            m_isNameTaken = IsNameTaken(m_nameBuffer); // 打った時だけ調べる（ファイルとプロジェクトを読むので、毎フレームは調べない）
        }
        ImGui::Checkbox(SelectDebugText(language, ".h と .cpp に分ける###Split", "Split into .h and .cpp###Split"), &m_isSplit);
        ImGui::SetItemTooltip("%s", SelectDebugText(language, "外すと .cpp 1 つ（宣言・中身・登録）。ほかのコードから型で使う時は分ける",
                                        "Off: one .cpp (declaration, body and registration). Split it when other code uses the type"));
        const bool isValid = IsValidComponentTypeName(m_nameBuffer);
        if (!isValid) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "英大文字で始め、英数字と _ だけ（64 文字まで）", "An uppercase letter first, then letters, digits and _ (up to 64)"));
        }
        if (isValid && m_isNameTaken) {
            ImGui::TextUnformatted(SelectDebugText(language, "同じ名前のファイルか型がある。別の名前にする。", "A file or type with this name exists. Choose another name."));
        }
        const bool canCommit = isValid && !m_isNameTaken;
        ImGui::BeginDisabled(!canCommit);
        const bool isOkPressed = ImGui::Button(SelectDebugText(language, "作る（Enter）###OK", "Create (Enter)###OK")) ||
            (canCommit && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)));
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool isCancelPressed = ImGui::Button(SelectDebugText(language, "やめる（Esc）###Cancel", "Cancel (Esc)###Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (isOkPressed && canCommit) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            // 作れなかった時も小窓で知らせる（理由はログ）
            m_isLastCreateFailed = CreateComponentFiles(m_nameBuffer, m_isSplit) != CreateResult::Created;
            m_shouldOpenCreatedNotice = true;
            return;
        }
        if (isCancelPressed) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void ComponentFileCommands::ShowCreatedNotice(DebugLanguage language) {
        if (m_shouldOpenCreatedNotice) {
            ImGui::OpenPopup(kCreatedNoticeId);
            m_shouldOpenCreatedNotice = false;
        }
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        const char* title = m_isLastCreateFailed ? SelectDebugText(language, "C++ の Component を作れなかった###ComponentFileCreatedNotice", "C++ component not created###ComponentFileCreatedNotice")
                                                 : SelectDebugText(language, "C++ の Component を作った###ComponentFileCreatedNotice", "C++ component created###ComponentFileCreatedNotice");
        if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
        if (m_isLastCreateFailed) {
            ImGui::TextUnformatted(SelectDebugText(language, "作れなかった。理由はログの窓にある（何も書いていないか、書いた物は戻した）。",
                                       "Could not create it. See the log for the reason (nothing was written, or what was written was rolled back)."));
        }
        else {
            ImGui::TextUnformatted(PathToUtf8(m_lastCreatedSource).c_str());
            ImGui::TextUnformatted(SelectDebugText(language, "ビルドし直すと、「Component を足す」の一覧に出る（ビルドは自動ではしない）。プロジェクトのファイルにも足した。",
                                       "Rebuild to list it in Add Component (it is not built automatically). It was also added to the project file."));
        }
        ImGui::PopTextWrapPos();
        if (ImGui::Button(SelectDebugText(language, "閉じる（Enter）###Close", "Close (Enter)###Close")) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
            ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
