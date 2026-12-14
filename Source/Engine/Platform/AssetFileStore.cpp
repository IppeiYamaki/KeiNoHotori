#include "Engine/Platform/AssetFileStore.h"

#if ENGINE_DEBUG_TOOLS

#include <format>
#include <system_error>
#include <utility>

#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/FileWrite.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    AssetFileStore::AssetFileStore(std::filesystem::path sourceRoot, std::filesystem::path copyRoot) : m_sourceRoot(std::move(sourceRoot)), m_copyRoot(std::move(copyRoot)) {}

    bool AssetFileStore::IsValidRelativePath(const std::filesystem::path& relativePath) {
        if (relativePath.empty() || relativePath.has_root_name() || relativePath.has_root_directory() || !relativePath.has_filename()) {
            return false;
        }
        const std::filesystem::path normal = relativePath.lexically_normal();
        if (normal.empty() || normal == "." || !normal.has_filename()) {
            return false;
        }
        // 正規化した後の頭が .. なら、Assets の外へ出る
        return *normal.begin() != "..";
    }

    bool AssetFileStore::TryWriteText(const std::filesystem::path& relativePath, std::string_view text) const {
        if (!IsWritable()) {
            ENGINE_LOG_ERROR(std::format("failed: {} cannot be written because the source asset folder is not set.", PathToUtf8(relativePath)));
            return false;
        }
        if (!IsValidRelativePath(relativePath)) {
            ENGINE_LOG_ERROR(std::format("failed: asset path must be relative and stay inside the asset folder ({}).", PathToUtf8(relativePath)));
            return false;
        }
        const std::filesystem::path relative = relativePath.lexically_normal();
        FileWriteError error;
        if (!TryWriteFileAtomically(m_sourceRoot / relative, text, {}, &error)) {
            ENGINE_LOG_ERROR(std::format("failed: cannot write {} ({}).", PathToUtf8(m_sourceRoot / relative), DescribeFileWriteError(error)));
            return false;
        }
        // 読む写し（同じフォルダなら写さない）
        std::error_code sameError;
        if (!m_copyRoot.empty() && !std::filesystem::equivalent(m_sourceRoot, m_copyRoot, sameError)) {
            if (!TryWriteFileAtomically(m_copyRoot / relative, text, {}, &error)) {
                ENGINE_LOG_ERROR(std::format("failed: cannot write the copy {} ({}). It is copied by the next build.", PathToUtf8(m_copyRoot / relative), DescribeFileWriteError(error)));
            }
        }
        return true;
    }

    std::optional<std::string> AssetFileStore::TryReadText(const std::filesystem::path& relativePath) const {
        if (!IsWritable() || !IsValidRelativePath(relativePath)) {
            return std::nullopt;
        }
        return TryReadFile(m_sourceRoot / relativePath.lexically_normal());
    }

    bool AssetFileStore::Exists(const std::filesystem::path& relativePath) const {
        if (!IsWritable() || !IsValidRelativePath(relativePath)) {
            return false;
        }
        std::error_code error;
        return std::filesystem::is_regular_file(m_sourceRoot / relativePath.lexically_normal(), error);
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
