#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace Engine {
    /// @brief TryWriteFileAtomically が失敗した段。
    enum class FileWriteStep : std::uint8_t {
        InvalidPath,           ///< path が空か、ファイルの名前が無い
        CreateParentDirectory, ///< 親のフォルダを作れなかった（m_code は std::error_code の値。CreateDirectory は Win32 のマクロなので、この名前にする）
        OpenTemp,              ///< 一時ファイル（<path>.tmp）を開けなかった（m_code は GetLastError。ほかのプロセスが書いている途中など）
        Write,                 ///< 一時ファイルに書けなかったか、ディスクに書き切れなかった（m_code は GetLastError）
        Backup,                ///< 前の path を backup に写せなかった（m_code は GetLastError。このときは path を置き換えない）
        Replace,               ///< 一時ファイルを path に置き換えられなかった（m_code は GetLastError）
    };

    /// @brief TryWriteFileAtomically が失敗した段と番号（ログは呼んだ側が出す）。
    struct FileWriteError {
        FileWriteStep m_step = FileWriteStep::InvalidPath;
        std::uint32_t m_code = 0; ///< Win32 のエラーの番号か、std::error_code の値
    };

    /// @brief ファイルを原子的に書く（セーブと設定用。FW12-SAV-001）。
    /// @param path       書くファイル（親のフォルダが無ければ作る）
    /// @param bytes      中身
    /// @param backupPath 空でなく path がもうあれば、置き換える前に、前の path をこの名前に写して残す（古い backup は置き換わる）
    /// @param outError   失敗したときの段と番号（nullptr なら書かない）
    /// @return 書けたら true
    /// @note  <path>.tmp に書いてディスクに書き切ってから（FlushFileBuffers）、MoveFileExW（MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH）の
    ///        1 回の名前替えで path に置き換える（同じボリュームの NTFS では、どの瞬間に落ちても、path は前か新のどちらかの完全な物。本体が無い瞬間が無い）。
    ///        backup は、置き換える前に path を <backupPath>.tmp に写して書き切り、名前替えで backupPath にする（backup も、どの瞬間に落ちても前か新の
    ///        完全な物）。写せなければ path を置き換えずに false（Backup）。
    ///        失敗したら、自分が書いた一時ファイルを消して false（開けなかった .tmp は、ほかのプロセスの書きかけかもしれないので消さない）。
    ///        同じ path を同時に書く 2 つのプロセスは、後に置き換えた方が残るか、片方が OpenTemp か Replace で失敗する。
    ///        ログは出さない（何のファイルかを知っている呼んだ側が出す。FileRead と同じ）。
    [[nodiscard]] bool TryWriteFileAtomically(const std::filesystem::path& path, std::span<const std::byte> bytes, const std::filesystem::path& backupPath = {}, FileWriteError* outError = nullptr);

    /// @brief 文字列（UTF-8 など。改行も文字コードも変えない）を原子的に書く。決まりはバイトの版と同じ。
    [[nodiscard]] bool TryWriteFileAtomically(const std::filesystem::path& path, std::string_view text, const std::filesystem::path& backupPath = {}, FileWriteError* outError = nullptr);

    /// @brief FileWriteError を "could not open the temporary file (error 5)" の形の文にする（ログ用）。
    [[nodiscard]] std::string DescribeFileWriteError(const FileWriteError& error);

    /// @brief from の名前を to に替える（to があれば置き換える。同じボリュームなら 1 回の名前替え。ログのファイルの 1 世代の控え。9e4b）。
    /// @param outErrorCode 失敗したときの GetLastError（nullptr なら書かない）
    /// @return 替えたら true（from が無いときも false）
    [[nodiscard]] bool TryMoveFileReplacing(const std::filesystem::path& from, const std::filesystem::path& to, std::uint32_t* outErrorCode = nullptr);

    /// @brief 終わりに足していくだけのファイル（ログのファイル。9e4b。JSON の設定とセーブではないので、FW12-SAV-001 の原子的な書き方の外）。
    /// @note  開くときに中身を空にする。ほかのプロセスには読むことだけを許す（動いている間にメモ帳で開ける）。Append は 1 回の WriteFile で OS に渡すだけで、
    ///        ディスクへの書き切り（FlushFileBuffers）は待たない（プロセスが落ちても、渡した行は残る）。鍵は持たない（使う側が守る）。ログは出さない。
    class AppendOnlyFile final {
    public:
        AppendOnlyFile() = default;
        ~AppendOnlyFile(); ///< Close を呼ぶ（CPP-OWN-004）
        AppendOnlyFile(const AppendOnlyFile&) = delete;
        AppendOnlyFile& operator=(const AppendOnlyFile&) = delete;

        /// @brief path を空にして開く（無ければ作る。親のフォルダは作らない）。開いていれば閉じてから開く。
        /// @param outErrorCode 失敗したときの GetLastError（nullptr なら書かない）
        /// @return 開けたら true
        [[nodiscard]] bool Open(const std::filesystem::path& path, std::uint32_t* outErrorCode = nullptr);

        /// @brief 終わりに bytes を足す（開いていなければ false）。
        /// @return 全部を渡せたら true
        [[nodiscard]] bool Append(std::span<const std::byte> bytes);

        /// @brief 終わりに文字列（UTF-8 など。改行も文字コードも変えない）を足す。決まりはバイトの版と同じ。
        [[nodiscard]] bool Append(std::string_view text);

        /// @brief 閉じる。何度呼んでもよい。
        void Close();

        /// @brief 開いているか。
        [[nodiscard]] bool IsOpen() const { return m_handle != nullptr; }

    private:
        void* m_handle = nullptr; ///< ファイルの HANDLE（閉じているときは nullptr。Windows のヘッダをここに出さないので void*）
    };
} // namespace Engine
