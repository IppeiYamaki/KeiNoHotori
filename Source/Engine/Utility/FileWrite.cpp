#include "Engine/Utility/FileWrite.h"

#include <algorithm>
#include <format>
#include <system_error>

#include <Windows.h>

namespace Engine {
    namespace {
        /// @brief 1 回の WriteFile で書く上限（DWORD の範囲に収める）。
        constexpr std::size_t kMaxWriteChunk = 1u << 30;

        /// @brief 置き換えの名前替えの旗（同じパスがあれば置き換え、ディスクに移るまで戻らない）。
        constexpr DWORD kMoveFlags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;

        void SetError(FileWriteError* outError, FileWriteStep step, std::uint32_t code) {
            if (outError != nullptr) {
                outError->m_step = step;
                outError->m_code = code;
            }
        }

        /// @brief 自分が書いた一時ファイルを消す（失敗しても何もしない。次の書きで上書きされる）。
        void RemoveTemporaryFile(const std::filesystem::path& temporaryPath) {
            std::error_code error;
            std::filesystem::remove(temporaryPath, error);
        }

        /// @brief path がふつうのファイルとしてあるか（無ければ backup を作らない）。
        [[nodiscard]] bool IsExistingFile(const std::filesystem::path& path) {
            const DWORD attributes = ::GetFileAttributesW(path.c_str());
            return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
        }

        /// @brief 一時ファイルを書いた結果。
        enum class TemporaryWriteResult {
            Written,    ///< 書き切って閉じた
            OpenFailed, ///< 開けなかった（ほかのプロセスの書きかけかもしれないので、消さない）
            WriteFailed ///< 開いたが書けなかった（自分の物なので消す）
        };

        /// @brief 一時ファイルに全部書き、ディスクに書き切って閉じる（共有なしで開くので、書いている間はほかのプロセスが開けない）。
        [[nodiscard]] TemporaryWriteResult WriteTemporaryFile(const std::filesystem::path& temporaryPath, std::span<const std::byte> bytes, FileWriteError* outError) {
            const HANDLE file = ::CreateFileW(temporaryPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) {
                SetError(outError, FileWriteStep::OpenTemp, ::GetLastError());
                return TemporaryWriteResult::OpenFailed;
            }
            std::size_t written = 0;
            while (written < bytes.size()) {
                const DWORD chunk = static_cast<DWORD>(std::min(bytes.size() - written, kMaxWriteChunk));
                DWORD done = 0;
                if (!::WriteFile(file, bytes.data() + written, chunk, &done, nullptr) || done == 0) {
                    SetError(outError, FileWriteStep::Write, ::GetLastError());
                    ::CloseHandle(file);
                    return TemporaryWriteResult::WriteFailed;
                }
                written += done;
            }
            // ディスクに書き切ってから置き換える（置き換えた後に落ちて、中身の無いファイルが残らないように）
            if (!::FlushFileBuffers(file)) {
                SetError(outError, FileWriteStep::Write, ::GetLastError());
                ::CloseHandle(file);
                return TemporaryWriteResult::WriteFailed;
            }
            if (!::CloseHandle(file)) {
                SetError(outError, FileWriteStep::Write, ::GetLastError());
                return TemporaryWriteResult::WriteFailed;
            }
            return TemporaryWriteResult::Written;
        }

        /// @brief 写したファイルを開いて、ディスクに書き切る（CopyFileW は書き切りを約束しないため）。
        [[nodiscard]] bool FlushExistingFile(const std::filesystem::path& path) {
            const HANDLE file = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) {
                return false;
            }
            const BOOL isFlushed = ::FlushFileBuffers(file);
            const BOOL isClosed = ::CloseHandle(file);
            return isFlushed && isClosed;
        }

        /// @brief path を backupPath に写す（<backupPath>.tmp に写して書き切り、名前替えで置き換える。古い backup が途中で壊れないように）。
        [[nodiscard]] bool TryCopyToBackup(const std::filesystem::path& path, const std::filesystem::path& backupPath, FileWriteError* outError) {
            std::filesystem::path temporaryBackupPath = backupPath;
            temporaryBackupPath += ".tmp";
            if (!::CopyFileW(path.c_str(), temporaryBackupPath.c_str(), FALSE)) {
                SetError(outError, FileWriteStep::Backup, ::GetLastError());
                RemoveTemporaryFile(temporaryBackupPath);
                return false;
            }
            if (!FlushExistingFile(temporaryBackupPath) || !::MoveFileExW(temporaryBackupPath.c_str(), backupPath.c_str(), kMoveFlags)) {
                SetError(outError, FileWriteStep::Backup, ::GetLastError());
                RemoveTemporaryFile(temporaryBackupPath);
                return false;
            }
            return true;
        }
    } // namespace

    bool TryWriteFileAtomically(const std::filesystem::path& path, std::span<const std::byte> bytes, const std::filesystem::path& backupPath, FileWriteError* outError) {
        if (path.empty() || !path.has_filename()) {
            SetError(outError, FileWriteStep::InvalidPath, 0);
            return false;
        }
        const std::filesystem::path directory = path.parent_path();
        if (!directory.empty()) {
            std::error_code error;
            std::filesystem::create_directories(directory, error);
            if (error) {
                SetError(outError, FileWriteStep::CreateParentDirectory, static_cast<std::uint32_t>(error.value()));
                return false;
            }
        }
        std::filesystem::path temporaryPath = path;
        temporaryPath += ".tmp";
        switch (WriteTemporaryFile(temporaryPath, bytes, outError)) {
        case TemporaryWriteResult::Written:
            break;
        case TemporaryWriteResult::OpenFailed:
            return false; // 開けなかった .tmp は消さない（ほかのプロセスの書きかけかもしれない）
        case TemporaryWriteResult::WriteFailed:
            RemoveTemporaryFile(temporaryPath);
            return false;
        }
        // 前の物を backup に残してから置き換える（本体が無い初回は残す物が無い）
        if (!backupPath.empty() && IsExistingFile(path) && !TryCopyToBackup(path, backupPath, outError)) {
            RemoveTemporaryFile(temporaryPath);
            return false;
        }
        // 1 回の名前替えで置き換える（ReplaceFileW は 2 段の名前替えで、その間に失敗するか落ちると、本体の名前のファイルが無くなるので使わない）
        if (!::MoveFileExW(temporaryPath.c_str(), path.c_str(), kMoveFlags)) {
            SetError(outError, FileWriteStep::Replace, ::GetLastError());
            RemoveTemporaryFile(temporaryPath);
            return false;
        }
        return true;
    }

    bool TryWriteFileAtomically(const std::filesystem::path& path, std::string_view text, const std::filesystem::path& backupPath, FileWriteError* outError) {
        return TryWriteFileAtomically(path, std::as_bytes(std::span<const char>(text.data(), text.size())), backupPath, outError);
    }

    std::string DescribeFileWriteError(const FileWriteError& error) {
        const char* step = "unknown step";
        switch (error.m_step) {
        case FileWriteStep::InvalidPath:
            return "the path is empty or has no file name";
        case FileWriteStep::CreateParentDirectory:
            step = "could not create the parent directory";
            break;
        case FileWriteStep::OpenTemp:
            step = "could not open the temporary file";
            break;
        case FileWriteStep::Write:
            step = "could not write the temporary file";
            break;
        case FileWriteStep::Backup:
            step = "could not copy the previous file to the backup";
            break;
        case FileWriteStep::Replace:
            step = "could not replace the file with the temporary file";
            break;
        }
        return std::format("{} (error {})", step, error.m_code);
    }

    bool TryMoveFileReplacing(const std::filesystem::path& from, const std::filesystem::path& to, std::uint32_t* outErrorCode) {
        if (::MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING) == FALSE) {
            if (outErrorCode != nullptr) {
                *outErrorCode = ::GetLastError();
            }
            return false;
        }
        return true;
    }

    AppendOnlyFile::~AppendOnlyFile() { Close(); }

    bool AppendOnlyFile::Open(const std::filesystem::path& path, std::uint32_t* outErrorCode) {
        Close();
        // 中身を空にして開く（CREATE_ALWAYS）。ほかのプロセスには読むことだけを許す（書く・消すは許さないので、2 つの起動が同じファイルに書き混ぜない）
        const HANDLE file = ::CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            if (outErrorCode != nullptr) {
                *outErrorCode = ::GetLastError();
            }
            return false;
        }
        m_handle = file;
        return true;
    }

    bool AppendOnlyFile::Append(std::span<const std::byte> bytes) {
        if (m_handle == nullptr) {
            return false;
        }
        std::size_t written = 0;
        while (written < bytes.size()) {
            const DWORD chunk = static_cast<DWORD>(std::min(bytes.size() - written, kMaxWriteChunk));
            DWORD done = 0;
            if (!::WriteFile(static_cast<HANDLE>(m_handle), bytes.data() + written, chunk, &done, nullptr) || done == 0) {
                return false;
            }
            written += done;
        }
        return true;
    }

    bool AppendOnlyFile::Append(std::string_view text) { return Append(std::as_bytes(std::span<const char>(text.data(), text.size()))); }

    void AppendOnlyFile::Close() {
        if (m_handle != nullptr) {
            ::CloseHandle(static_cast<HANDLE>(m_handle));
            m_handle = nullptr;
        }
    }
} // namespace Engine
