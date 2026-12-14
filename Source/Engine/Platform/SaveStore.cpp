#include "Engine/Platform/SaveStore.h"

#include <algorithm>
#include <array>
#include <format>
#include <system_error>
#include <utility>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/FileWrite.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        constexpr std::string_view kExtension = ".json";
        constexpr std::string_view kBackupExtension = ".json.bak";
        constexpr std::string_view kBrokenExtension = ".json.broken";
        constexpr std::string_view kFormatKey = "format";
        constexpr std::string_view kVersionKey = "version";
        constexpr std::string_view kDataKey = "data";

        /// @brief text が、大文字の英字で書いた reserved と、英字の大文字小文字を問わずに同じか。
        [[nodiscard]] bool EqualsIgnoringAsciiCase(std::string_view text, std::string_view reserved) {
            return text.size() == reserved.size() && std::equal(text.begin(), text.end(), reserved.begin(), [](char a, char b) {
                const char upperA = (a >= 'a' && a <= 'z') ? static_cast<char>(a - 'a' + 'A') : a;
                return upperA == b;
            });
        }

        /// @brief Windows の予約された装置の名前か（CON、PRN、AUX、NUL、COM0〜9、LPT0〜9。大文字小文字を問わない。拡張子を付けても装置として
        ///        開かれることがあるので、name に使わない）。
        [[nodiscard]] bool IsReservedDeviceName(std::string_view name) {
            constexpr std::array<std::string_view, 4> kNames = { "CON", "PRN", "AUX", "NUL" };
            for (const std::string_view reserved : kNames) {
                if (EqualsIgnoringAsciiCase(name, reserved)) {
                    return true;
                }
            }
            if (name.size() == 4 && name[3] >= '0' && name[3] <= '9') {
                const std::string_view prefix = name.substr(0, 3);
                return EqualsIgnoringAsciiCase(prefix, "COM") || EqualsIgnoringAsciiCase(prefix, "LPT");
            }
            return false;
        }
    } // namespace

    SaveStore::~SaveStore() { Finalize(); }

    bool SaveStore::Initialize(const std::filesystem::path& directory) {
        if (m_isInitialized) {
            return true;
        }
        if (directory.empty()) {
            ENGINE_LOG_ERROR("failed: the directory is empty (set ApplicationSettings::m_userDataDirectory).");
            return false;
        }
        m_directory = directory;
        m_ownerThread = std::this_thread::get_id();
        m_isInitialized = true;
        return true;
    }

    void SaveStore::Finalize() {
        m_directory.clear();
        m_unreadableNames.clear();
        m_writingNames.clear();
        m_isInitialized = false;
    }

    bool SaveStore::IsValidName(std::string_view name) {
        if (name.empty() || name.size() > kMaxNameLength) {
            return false;
        }
        for (const char c : name) {
            const bool isValid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
            if (!isValid) {
                return false;
            }
        }
        return !IsReservedDeviceName(name);
    }

    std::optional<std::filesystem::path> SaveStore::TryMakePath(std::string_view name) const {
        if (!m_isInitialized || !IsValidName(name)) {
            return std::nullopt;
        }
        std::filesystem::path path = m_directory / name;
        path += kExtension;
        return path;
    }

    std::filesystem::path SaveStore::MakeSiblingPath(const std::filesystem::path& path, std::string_view extension) {
        std::filesystem::path sibling = path.parent_path() / path.stem();
        sibling += extension;
        return sibling;
    }

    bool SaveStore::HasFile(std::string_view name) const {
        const std::optional<std::filesystem::path> path = TryMakePath(name);
        if (!path) {
            return false;
        }
        std::error_code error;
        return std::filesystem::is_regular_file(*path, error) && !error;
    }

    bool SaveStore::IsMarkedUnreadable(std::string_view name) const {
        return std::ranges::any_of(m_unreadableNames, [name](const std::string& entry) { return entry == name; });
    }

    void SaveStore::MarkUnreadable(std::string_view name) {
        ENGINE_ASSERT(!m_isInitialized || std::this_thread::get_id() == m_ownerThread, "SaveStore::MarkUnreadable is called from a thread other than the one that initialized it (main thread only).");
        if (IsValidName(name) && !IsMarkedUnreadable(name)) {
            m_unreadableNames.emplace_back(name);
        }
    }

    bool SaveStore::TrySave(std::string_view name, std::string_view format, int version, JsonValue data) {
        ENGINE_ASSERT(!m_isInitialized || std::this_thread::get_id() == m_ownerThread, "SaveStore::TrySave is called from a thread other than the one that initialized it (main thread only).");
        std::optional<SavePlan> plan = TryPrepareSave(name, format, version, std::move(data));
        if (!plan) {
            return false;
        }
        const SaveWriteResult result = WriteSavePlan(*plan);
        return FinishSave(*plan, result);
    }

    std::optional<SavePlan> SaveStore::TryPrepareSave(std::string_view name, std::string_view format, int version, JsonValue data) {
        ENGINE_ASSERT(!m_isInitialized || std::this_thread::get_id() == m_ownerThread, "SaveStore::TryPrepareSave is called from a thread other than the one that initialized it (main thread only).");
        if (!m_isInitialized) {
            ENGINE_LOG_ERROR("failed: SaveStore is not initialized.");
            return std::nullopt;
        }
        if (!IsValidName(name) || !IsValidName(format)) {
            ENGINE_LOG_ERROR(std::format("failed: the name '{}' or the format '{}' is invalid (1 to {} ASCII letters, digits and '_' only, and not a reserved name).", name, format, kMaxNameLength));
            return std::nullopt;
        }
        if (version < 0) {
            ENGINE_LOG_ERROR(std::format("failed: the version {} of the save '{}' is negative.", version, name));
            return std::nullopt;
        }
        const std::optional<std::filesystem::path> path = TryMakePath(name);
        if (!path) {
            return std::nullopt;
        }
        // 同じ name の書き込みは 1 つずつ（2 つの書き込みが、同じ一時ファイルと .bak を取り合わないように）
        if (std::ranges::find(m_writingNames, name) != m_writingNames.end()) {
            ENGINE_LOG_WARN(std::format("The save '{}' is still being written. Finish it before saving again.", name));
            return std::nullopt;
        }
        SavePlan plan;
        plan.m_name = std::string(name);
        plan.m_format = std::string(format);
        plan.m_version = version;
        plan.m_path = *path;
        // 読めなかった本体は、.bak（前の良い物）を潰さないように <name>.json.broken に退かす（壊れた物を黙って消さない）
        plan.m_isUnreadable = IsMarkedUnreadable(name);
        plan.m_hadFile = HasFile(name);
        plan.m_backupPath = MakeSiblingPath(*path, plan.m_isUnreadable ? kBrokenExtension : kBackupExtension);
        plan.m_document = JsonValue::MakeObject();
        plan.m_document.Set(kFormatKey, format);
        plan.m_document.Set(kVersionKey, version);
        plan.m_document.Set(kDataKey, std::move(data));
        m_writingNames.push_back(plan.m_name);
        return plan;
    }

    SaveWriteResult WriteSavePlan(const SavePlan& plan) {
        SaveWriteResult result;
        const std::string text = WriteJson(plan.m_document, JsonWriteStyle::Pretty);
        result.m_isWritten = TryWriteFileAtomically(plan.m_path, text, plan.m_backupPath, &result.m_error);
        result.m_byteCount = result.m_isWritten ? text.size() : 0;
        return result;
    }

    bool SaveStore::FinishSave(const SavePlan& plan, const SaveWriteResult& result) {
        ENGINE_ASSERT(!m_isInitialized || std::this_thread::get_id() == m_ownerThread, "SaveStore::FinishSave is called from a thread other than the one that initialized it (main thread only).");
        const auto writing = std::ranges::find(m_writingNames, plan.m_name);
        if (!m_isInitialized || writing == m_writingNames.end()) {
            ENGINE_LOG_ERROR(std::format("failed: the save '{}' was not prepared by this SaveStore (or is already finished).", plan.m_name));
            return false;
        }
        m_writingNames.erase(writing);
        if (!result.m_isWritten) {
            ENGINE_LOG_ERROR(std::format("failed: the save '{}' could not be written ({}): {}", plan.m_name, DescribeFileWriteError(result.m_error), PathToUtf8(plan.m_path)));
            return false;
        }
        if (plan.m_isUnreadable) {
            std::erase(m_unreadableNames, plan.m_name);
            if (plan.m_hadFile) {
                ENGINE_LOG_WARN(std::format("The unreadable save file '{}' is kept as {} (the backup .bak is not overwritten).", plan.m_name, PathToUtf8(plan.m_backupPath)));
            }
        }
        ENGINE_LOG_INFO(std::format("Saved '{}' (format {}, version {}): {}", plan.m_name, plan.m_format, plan.m_version, PathToUtf8(plan.m_path)));
        return true;
    }

    std::optional<SaveDocument> SaveStore::TryLoad(std::string_view name, std::string_view expectedFormat) {
        ENGINE_ASSERT(!m_isInitialized || std::this_thread::get_id() == m_ownerThread, "SaveStore::TryLoad is called from a thread other than the one that initialized it (main thread only).");
        if (!m_isInitialized) {
            ENGINE_LOG_ERROR("failed: SaveStore is not initialized.");
            return std::nullopt;
        }
        if (!IsValidName(name) || !IsValidName(expectedFormat)) {
            ENGINE_LOG_ERROR(std::format("failed: the name '{}' or the format '{}' is invalid (1 to {} ASCII letters, digits and '_' only, and not a reserved name).", name, expectedFormat, kMaxNameLength));
            return std::nullopt;
        }
        const std::optional<std::filesystem::path> path = TryMakePath(name);
        if (!path) {
            return std::nullopt;
        }
        SaveDocument document;
        const LoadResult result = TryLoadFile(*path, expectedFormat, document);
        if (result == LoadResult::Loaded) {
            return document;
        }
        if (result == LoadResult::Missing) {
            return std::nullopt; // 無いのはふつう（ログは出さない。.bak も見ない。手で本体を消して既定に戻す使い方のため）
        }
        // 読めなかった本体は、次の TrySave で .broken に退かす（.bak を潰さない）
        MarkUnreadable(name);
        if (result == LoadResult::WrongFormat) {
            return std::nullopt; // 別の物を写した事故なので、.bak も見ない（Error を出してある）
        }
        // 本体が壊れている。前の保存（.bak）があれば、それを読んで Warn を出す
        const std::filesystem::path backupPath = MakeSiblingPath(*path, kBackupExtension);
        SaveDocument backup;
        const LoadResult backupResult = TryLoadFile(backupPath, expectedFormat, backup);
        if (backupResult != LoadResult::Loaded) {
            ENGINE_LOG_ERROR(std::format("failed: the save '{}' is broken and the backup could not be loaded either: {}", name, PathToUtf8(backupPath)));
            return std::nullopt;
        }
        ENGINE_LOG_WARN(std::format("Loaded the backup of the save '{}' because the save file is broken: {}", name, PathToUtf8(backupPath)));
        return backup;
    }

    SaveStore::LoadResult SaveStore::TryLoadFile(const std::filesystem::path& path, std::string_view expectedFormat, SaveDocument& outDocument) const {
        std::error_code error;
        const std::uintmax_t size = std::filesystem::file_size(path, error);
        if (error) {
            std::error_code existsError;
            if (!std::filesystem::exists(path, existsError) || existsError) {
                return LoadResult::Missing;
            }
            ENGINE_LOG_ERROR(std::format("failed: the size of the save file could not be read (error={}): {}", error.value(), PathToUtf8(path)));
            return LoadResult::Broken;
        }
        if (size > kMaxFileSize) {
            ENGINE_LOG_ERROR(std::format("failed: the save file is too large ({} bytes, {} at most): {}", size, kMaxFileSize, PathToUtf8(path)));
            return LoadResult::Broken;
        }
        const std::optional<std::string> text = TryReadFile(path);
        if (!text) {
            ENGINE_LOG_ERROR(std::format("failed: the save file could not be read: {}", PathToUtf8(path)));
            return LoadResult::Broken;
        }
        JsonParseError parseError;
        std::optional<JsonValue> value = TryParseJson(*text, &parseError);
        if (!value) {
            ENGINE_LOG_ERROR(std::format("failed: the save file could not be parsed ({}): {}", DescribeJsonParseError(parseError), PathToUtf8(path)));
            return LoadResult::Broken;
        }
        const JsonValue* format = value->Find(kFormatKey);
        const JsonValue* version = value->Find(kVersionKey);
        JsonValue* data = value->Find(kDataKey);
        if (!value->IsObject() || format == nullptr || !format->IsString() || version == nullptr || !version->IsNumber() || version->GetInt(-1) < 0 || data == nullptr) {
            ENGINE_LOG_ERROR(std::format("failed: the save file is not a save document (an object with \"format\" (string), \"version\" (integer, 0 or more) and \"data\" is required): {}", PathToUtf8(path)));
            return LoadResult::Broken;
        }
        if (format->GetString() != expectedFormat) {
            ENGINE_LOG_ERROR(std::format("failed: the save file has the format '{}' but '{}' is expected: {}", format->GetString(), expectedFormat, PathToUtf8(path)));
            return LoadResult::WrongFormat;
        }
        outDocument.m_format = std::string(format->GetString());
        outDocument.m_version = version->GetInt();
        outDocument.m_data = std::move(*data);
        return LoadResult::Loaded;
    }

    bool SaveStore::TryDelete(std::string_view name) {
        ENGINE_ASSERT(!m_isInitialized || std::this_thread::get_id() == m_ownerThread, "SaveStore::TryDelete is called from a thread other than the one that initialized it (main thread only).");
        const std::optional<std::filesystem::path> path = TryMakePath(name);
        if (!path) {
            ENGINE_LOG_ERROR(std::format("failed: the name '{}' is invalid or SaveStore is not initialized.", name));
            return false;
        }
        bool isDeleted = true;
        for (const std::filesystem::path& target : { *path, MakeSiblingPath(*path, kBackupExtension), MakeSiblingPath(*path, kBrokenExtension) }) {
            std::error_code error;
            std::filesystem::remove(target, error); // 無ければ false を返すだけで、error は立たない
            if (error) {
                ENGINE_LOG_ERROR(std::format("failed: std::filesystem::remove for the save '{}' (error={}): {}", name, error.value(), PathToUtf8(target)));
                isDeleted = false;
            }
        }
        std::erase(m_unreadableNames, std::string(name));
        return isDeleted;
    }
} // namespace Engine
