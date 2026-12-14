#include "Engine/DebugTools/ExternalEditor.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <system_error>
#include <vector>

#include <Windows.h>
#include <ShlObj.h>
#include <shellapi.h>

#include "Engine/Platform/UserDataFolder.h"
#include "Engine/Utility/Json.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        constexpr DWORD kVswhereTimeoutMilliseconds = 10000;        ///< vswhere を待つ上限（ふつうは数百ミリ秒）
        constexpr std::size_t kVswhereMaxOutputBytes = 1024 * 1024; ///< vswhere の出力を読む上限（バイト）

        /// @brief コードのエディターで開く拡張子（英字は小文字）。
        constexpr std::array<std::wstring_view, 11> kCodeEditorExtensions = { L".cpp", L".h", L".hpp", L".inl", L".ixx", L".hlsl", L".hlsli", L".md", L".json", L".txt", L".mtl" };

        /// @brief OS の既定のアプリで開く拡張子（テクスチャ・形・モーション・音。英字は小文字。実行できる種類は入れない）。
        constexpr std::array<std::wstring_view, 21> kShellExtensions = { L".png", L".jpg", L".jpeg", L".bmp", L".gif", L".tif", L".tiff", L".webp", L".obj", L".pmx",
            L".gltf", L".glb", L".fbx", L".vrm", L".vmd", L".vrma", L".wav", L".mp3", L".flac", L".m4a", L".wma" };

        /// @brief 英字だけを小文字にする（拡張子と設定の名前を比べるため）。
        template <typename Char>
        [[nodiscard]] std::basic_string<Char> ToLowerAscii(std::basic_string_view<Char> text) {
            std::basic_string<Char> lower(text);
            std::transform(lower.begin(), lower.end(), lower.begin(), [](Char c) { return c >= 'A' && c <= 'Z' ? static_cast<Char>(c - 'A' + 'a') : c; });
            return lower;
        }

        /// @brief 版の文字の、最初の . の前（大きい版。"18.10.1" → "18"）。
        [[nodiscard]] std::string_view GetMajorVersion(std::string_view version) { return version.substr(0, version.find('.')); }

        /// @brief 版の文字の、次の数の部分（読めた所を進める。数でなければ 0）。
        [[nodiscard]] std::uint64_t TakeVersionPart(std::string_view& text) {
            std::uint64_t value = 0;
            std::size_t index = 0;
            for (; index < text.size() && text[index] != '.'; ++index) {
                if (text[index] >= '0' && text[index] <= '9') {
                    value = value * 10 + static_cast<std::uint64_t>(text[index] - '0');
                }
            }
            text.remove_prefix(index < text.size() ? index + 1 : index);
            return value;
        }

        /// @brief 知っているフォルダ（取れなければ空）。
        [[nodiscard]] std::optional<std::filesystem::path> TryGetKnownFolder(const KNOWNFOLDERID& id) {
            PWSTR folder = nullptr;
            std::optional<std::filesystem::path> path;
            if (SUCCEEDED(::SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &folder)) && folder != nullptr) {
                path = std::filesystem::path(folder);
            }
            // 失敗したときも解放する（SHGetKnownFolderPath の決まり）
            ::CoTaskMemFree(folder);
            return path;
        }

        [[nodiscard]] bool IsRegularFile(const std::filesystem::path& path) {
            std::error_code error;
            return !path.empty() && std::filesystem::is_regular_file(path, error) && !error;
        }

        /// @brief vswhere を走らせ、標準出力を読む（読めなければ空）。shell を通さず、窓を出さない。
        /// @note  kVswhereTimeoutMilliseconds を過ぎるか、出力が kVswhereMaxOutputBytes を越えたら、子を止めて空を返す（読むのは PeekNamedPipe で読める分だけにし、
        ///        ReadFile で止まり続けない）。子に渡すハンドルは、書く側のパイプだけにする（PROC_THREAD_ATTRIBUTE_HANDLE_LIST。ほかの継承できるハンドルを渡さない）。
        [[nodiscard]] std::string RunVswhere(const std::filesystem::path& vswhere) {
            SECURITY_ATTRIBUTES attributes{ sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
            HANDLE readPipe = nullptr;
            HANDLE writePipe = nullptr;
            if (!::CreatePipe(&readPipe, &writePipe, &attributes, 0)) {
                return {};
            }
            // 読む側は子に渡さない
            ::SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
            // 子に渡すハンドルを、書く側のパイプだけに絞る
            SIZE_T attributeBytes = 0;
            ::InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
            std::vector<std::byte> attributeStorage(attributeBytes);
            auto* const attributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
            const bool isAttributeListReady = attributeBytes > 0 && ::InitializeProcThreadAttributeList(attributeList, 1, 0, &attributeBytes);
            const bool hasHandleList =
                isAttributeListReady && ::UpdateProcThreadAttribute(attributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &writePipe, sizeof(writePipe), nullptr, nullptr);
            STARTUPINFOEXW startup{};
            startup.StartupInfo.cb = sizeof(startup);
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdInput = nullptr;
            startup.StartupInfo.hStdOutput = writePipe;
            startup.StartupInfo.hStdError = nullptr;
            startup.lpAttributeList = attributeList;
            std::wstring commandLine = QuoteCommandLineArgument(vswhere.native()) + L" -all -prerelease -format json -utf8 -nologo";
            PROCESS_INFORMATION process{};
            const BOOL isCreated = hasHandleList && ::CreateProcessW(vswhere.c_str(), commandLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &startup.StartupInfo, &process);
            const DWORD createError = ::GetLastError();
            if (isAttributeListReady) {
                ::DeleteProcThreadAttributeList(attributeList);
            }
            // 書く側は子だけが持つ（閉じないと、子が終わってもパイプが閉じない）
            ::CloseHandle(writePipe);
            std::string output;
            if (isCreated) {
                const ULONGLONG deadline = ::GetTickCount64() + kVswhereTimeoutMilliseconds;
                bool isAborted = false;
                std::array<char, 4096> buffer{};
                for (;;) {
                    // 書く側が全部閉じ、残りも読み終えると、PeekNamedPipe は失敗する（ERROR_BROKEN_PIPE）
                    DWORD availableBytes = 0;
                    if (!::PeekNamedPipe(readPipe, nullptr, 0, nullptr, &availableBytes, nullptr)) {
                        break;
                    }
                    if (availableBytes > 0) {
                        DWORD readBytes = 0;
                        const DWORD wantBytes = std::min(availableBytes, static_cast<DWORD>(buffer.size()));
                        if (!::ReadFile(readPipe, buffer.data(), wantBytes, &readBytes, nullptr) || readBytes == 0) {
                            break;
                        }
                        output.append(buffer.data(), readBytes);
                        if (output.size() > kVswhereMaxOutputBytes) {
                            isAborted = true;
                            break;
                        }
                        continue;
                    }
                    if (::GetTickCount64() >= deadline) {
                        isAborted = true;
                        break;
                    }
                    // 子が書くか終わるのを、少しずつ待つ
                    ::WaitForSingleObject(process.hProcess, 10);
                }
                if (isAborted) {
                    ::TerminateProcess(process.hProcess, 1);
                    ENGINE_LOG_WARN(std::format("vswhere was stopped because it took longer than {} ms or wrote more than {} bytes: {}", kVswhereTimeoutMilliseconds,
                        kVswhereMaxOutputBytes, PathToUtf8(vswhere)));
                    output.clear();
                }
                ::CloseHandle(process.hThread);
                ::CloseHandle(process.hProcess);
            }
            else {
                ENGINE_LOG_WARN(std::format("vswhere could not be started (CreateProcessW, error {}): {}", createError, PathToUtf8(vswhere)));
            }
            ::CloseHandle(readPipe);
            return output;
        }
    } // namespace

    ProjectOpenTarget ClassifyProjectOpenTarget(const std::filesystem::path& path) {
        const std::wstring extension = ToLowerAscii<wchar_t>(path.extension().native());
        if (std::find(kCodeEditorExtensions.begin(), kCodeEditorExtensions.end(), extension) != kCodeEditorExtensions.end()) {
            return ProjectOpenTarget::CodeEditor;
        }
        if (std::find(kShellExtensions.begin(), kShellExtensions.end(), extension) != kShellExtensions.end()) {
            return ProjectOpenTarget::Shell;
        }
        return ProjectOpenTarget::None;
    }

    std::wstring QuoteCommandLineArgument(std::wstring_view argument) {
        if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos) {
            return std::wstring(argument);
        }
        std::wstring quoted = L"\"";
        for (std::size_t index = 0;; ++index) {
            // 続く \ を数える
            std::size_t backslashes = 0;
            while (index < argument.size() && argument[index] == L'\\') {
                ++backslashes;
                ++index;
            }
            if (index == argument.size()) {
                // 閉じる " の前の \ は倍にする（閉じる " を逃がさないため）
                quoted.append(backslashes * 2, L'\\');
                break;
            }
            if (argument[index] == L'"') {
                // " の前の \ は倍にし、" は \" にする
                quoted.append(backslashes * 2 + 1, L'\\');
                quoted.push_back(L'"');
            }
            else {
                quoted.append(backslashes, L'\\');
                quoted.push_back(argument[index]);
            }
        }
        quoted.push_back(L'"');
        return quoted;
    }

    std::wstring BuildCodeEditorArguments(const CodeEditor& editor, const std::filesystem::path& file, std::optional<std::uint32_t> line) {
        const bool hasLine = line.has_value() && *line > 0;
        switch (editor.m_kind) {
        case CodeEditorKind::VisualStudio: {
            std::wstring arguments = L"/Edit " + QuoteCommandLineArgument(file.native());
            if (hasLine) {
                arguments += L" /Command " + QuoteCommandLineArgument(std::format(L"Edit.GoTo {}", *line));
            }
            return arguments;
        }
        case CodeEditorKind::VisualStudioCode:
            if (hasLine) {
                return L"--goto " + QuoteCommandLineArgument(std::format(L"{}:{}", file.native(), *line));
            }
            return QuoteCommandLineArgument(file.native());
        default:
            return QuoteCommandLineArgument(file.native());
        }
    }

    int CompareVersionText(std::string_view a, std::string_view b) {
        while (!a.empty() || !b.empty()) {
            const std::uint64_t partA = TakeVersionPart(a);
            const std::uint64_t partB = TakeVersionPart(b);
            if (partA != partB) {
                return partA > partB ? 1 : -1;
            }
        }
        return 0;
    }

    std::vector<CodeEditor> ParseVswhereJson(std::string_view json) {
        std::vector<CodeEditor> editors;
        const std::optional<JsonValue> root = TryParseJson(json);
        if (!root || !root->IsArray()) {
            return editors;
        }
        for (std::size_t index = 0; index < root->GetSize(); ++index) {
            const JsonValue* instance = root->At(index);
            if (instance == nullptr || !instance->IsObject()) {
                continue;
            }
            const std::optional<std::filesystem::path> productPath = TryUtf8ToPath(instance->GetMemberString("productPath"));
            const std::string_view version = instance->GetMemberString("installationVersion");
            // devenv.exe の物だけ（Build Tools などは開けない）
            if (!productPath || ToLowerAscii<wchar_t>(productPath->filename().native()) != L"devenv.exe" || GetMajorVersion(version).empty()) {
                continue;
            }
            CodeEditor editor;
            editor.m_kind = CodeEditorKind::VisualStudio;
            editor.m_id = std::format("visualstudio:{}", GetMajorVersion(version));
            editor.m_displayName = std::string(instance->GetMemberString("displayName", "Visual Studio"));
            editor.m_executable = *productPath;
            editor.m_version = std::string(version);
            editors.push_back(std::move(editor));
        }
        // 新しい版を先に。同じ大きい版（例 正式版と Preview）は、新しい方の 1 つだけ残す（設定の名前が重ならないように）
        std::stable_sort(editors.begin(), editors.end(), [](const CodeEditor& a, const CodeEditor& b) { return CompareVersionText(a.m_version, b.m_version) > 0; });
        std::vector<CodeEditor> unique;
        for (CodeEditor& editor : editors) {
            if (std::none_of(unique.begin(), unique.end(), [&editor](const CodeEditor& kept) { return kept.m_id == editor.m_id; })) {
                unique.push_back(std::move(editor));
            }
        }
        return unique;
    }

    std::optional<std::size_t> ResolveCodeEditorSetting(std::span<const CodeEditor> editors, std::string_view setting) {
        if (editors.empty()) {
            return std::nullopt;
        }
        const std::string name = ToLowerAscii<char>(setting);
        if (name.empty() || name == kCodeEditorAuto) {
            return 0;
        }
        for (std::size_t index = 0; index < editors.size(); ++index) {
            if (editors[index].m_id == name) {
                return index;
            }
        }
        return std::nullopt;
    }

    std::vector<CodeEditor> FindCodeEditors() {
        std::vector<CodeEditor> editors;
        // Visual Studio（vswhere。新しい版が先）
        const std::optional<std::filesystem::path> programFilesX86 = TryGetKnownFolder(FOLDERID_ProgramFilesX86);
        const std::filesystem::path vswhere = programFilesX86 ? *programFilesX86 / L"Microsoft Visual Studio" / L"Installer" / L"vswhere.exe" : std::filesystem::path();
        if (IsRegularFile(vswhere)) {
            for (CodeEditor& editor : ParseVswhereJson(RunVswhere(vswhere))) {
                if (IsRegularFile(editor.m_executable)) {
                    editors.push_back(std::move(editor));
                }
            }
        }
        // VS Code（利用者ごとの入れ方と、全員の入れ方）
        std::vector<std::filesystem::path> codeCandidates;
        if (const std::optional<std::filesystem::path> localAppData = TryGetLocalAppDataFolder()) {
            codeCandidates.push_back(*localAppData / L"Programs" / L"Microsoft VS Code" / L"Code.exe");
        }
        if (const std::optional<std::filesystem::path> programFiles = TryGetKnownFolder(FOLDERID_ProgramFiles)) {
            codeCandidates.push_back(*programFiles / L"Microsoft VS Code" / L"Code.exe");
        }
        for (const std::filesystem::path& candidate : codeCandidates) {
            if (IsRegularFile(candidate)) {
                editors.push_back(CodeEditor{ CodeEditorKind::VisualStudioCode, "vscode", "Visual Studio Code", candidate, {} });
                break;
            }
        }
        // メモ帳（System32）
        if (const std::optional<std::filesystem::path> system = TryGetKnownFolder(FOLDERID_System); system && IsRegularFile(*system / L"notepad.exe")) {
            editors.push_back(CodeEditor{ CodeEditorKind::Notepad, "notepad", "Notepad", *system / L"notepad.exe", {} });
        }
        return editors;
    }

    bool TryOpenInCodeEditor(const CodeEditor& editor, const std::filesystem::path& file, std::optional<std::uint32_t> line) {
        if (!IsRegularFile(file)) {
            ENGINE_LOG_WARN(std::format("The file is not opened because it does not exist: {}", PathToUtf8(file)));
            return false;
        }
        if (!IsRegularFile(editor.m_executable)) {
            ENGINE_LOG_WARN(std::format("The editor '{}' was not found: {}", editor.m_displayName, PathToUtf8(editor.m_executable)));
            return false;
        }
        // 1 本目は exe 自身（argv[0]）。exe は lpApplicationName で渡すので、名前の探し方に頼らない
        std::wstring commandLine = QuoteCommandLineArgument(editor.m_executable.native()) + L" " + BuildCodeEditorArguments(editor, file, line);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!::CreateProcessW(editor.m_executable.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
            ENGINE_LOG_WARN(std::format("The file could not be opened in '{}' (CreateProcessW, error {}): {}", editor.m_displayName, ::GetLastError(), PathToUtf8(file)));
            return false;
        }
        // 待たない
        ::CloseHandle(process.hThread);
        ::CloseHandle(process.hProcess);
        return true;
    }

    bool TryOpenWithShell(const std::filesystem::path& file) {
        if (ClassifyProjectOpenTarget(file) != ProjectOpenTarget::Shell) {
            ENGINE_LOG_WARN(std::format("The file is not opened with the default app because of its kind: {}", PathToUtf8(file)));
            return false;
        }
        if (!IsRegularFile(file)) {
            ENGINE_LOG_WARN(std::format("The file is not opened because it does not exist: {}", PathToUtf8(file)));
            return false;
        }
        // 32 以下は失敗（ShellExecuteW の決まり）。動詞は種類の既定の物（音の "play" など）。関連付けが無いときだけ「アプリを選ぶ」の窓（ほかの失敗では出さない）
        auto result = reinterpret_cast<std::intptr_t>(::ShellExecuteW(nullptr, nullptr, file.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (result == SE_ERR_NOASSOC) {
            result = reinterpret_cast<std::intptr_t>(::ShellExecuteW(nullptr, L"openas", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        }
        if (result <= 32) {
            ENGINE_LOG_WARN(std::format("The file could not be opened with the default app (ShellExecuteW returned {}): {}", result, PathToUtf8(file)));
            return false;
        }
        return true;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
