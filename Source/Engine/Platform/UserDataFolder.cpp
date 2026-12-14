#include "Engine/Platform/UserDataFolder.h"

#include <cstdint>
#include <format>
#include <system_error>

#include <Windows.h>
#include <ShlObj.h>
#include <shellapi.h>

#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    std::optional<std::filesystem::path> TryGetLocalAppDataFolder() {
        PWSTR folder = nullptr;
        const HRESULT result = ::SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &folder);
        std::optional<std::filesystem::path> path;
        if (SUCCEEDED(result) && folder != nullptr) {
            path = std::filesystem::path(folder);
        }
        // 失敗したときも解放する（SHGetKnownFolderPath の決まり）
        ::CoTaskMemFree(folder);
        if (!path) {
            ENGINE_LOG_WARN(std::format("The local app data folder could not be found (SHGetKnownFolderPath, hr=0x{:08X}).", static_cast<unsigned int>(result)));
        }
        return path;
    }

    bool TryOpenFolderInShell(const std::filesystem::path& folder) {
        std::error_code error;
        if (folder.empty() || !std::filesystem::is_directory(folder, error) || error) {
            ENGINE_LOG_WARN(std::format("The folder is not opened because it does not exist: {}", PathToUtf8(folder)));
            return false;
        }
        // 32 以下は失敗（ShellExecuteW の決まり。値はエラーの種類）
        const auto result = reinterpret_cast<std::intptr_t>(::ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32) {
            ENGINE_LOG_WARN(std::format("The folder could not be opened (ShellExecuteW returned {}): {}", result, PathToUtf8(folder)));
            return false;
        }
        return true;
    }
} // namespace Engine
