#pragma once

#if ENGINE_DEBUG_TOOLS

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Engine {
    /// @brief エディターが Game の資産（Scene のファイル、Material の資産）を書く口（Debug と Development だけ。エンジン化の E2 ⑤）。
    /// @note  ソースの Assets（正本）に書き、実行ファイルの隣の Assets（読む写し）にも同じ物を書く（ビルドし直さなくても読み直せる）。どちらも
    ///        TryWriteFileAtomically で原子的に書き、.bak は作らない（git で戻せるため）。パスは Assets からの相対パスだけを受ける（絶対パス、Assets の外へ出る ..、
    ///        空の名前は断る）。ログは、失敗したときに Error を出す。利用者のデータ（SaveStore）とは別の物（FW12-SAV-002 の外）。
    class AssetFileStore final {
    public:
        AssetFileStore() = default;

        /// @param sourceRoot ソースの Assets（ApplicationSettings::m_projectAssetSourceDirectory。空なら書けない）
        /// @param copyRoot   実行ファイルの隣の Assets（ApplicationSettings::m_projectAssetRoot。空か sourceRoot と同じなら写さない）
        AssetFileStore(std::filesystem::path sourceRoot, std::filesystem::path copyRoot);

        /// @brief 書けるか（ソースの Assets があるか）。
        [[nodiscard]] bool IsWritable() const { return !m_sourceRoot.empty(); }

        /// @brief パスが Assets からの相対パスとして使えるか（絶対パス、Assets の外へ出る ..、空の名前は false）。
        [[nodiscard]] static bool IsValidRelativePath(const std::filesystem::path& relativePath);

        /// @brief 正本と写しの両方に、文字を原子的に書く。
        /// @return 正本に書けたら true（写しに書けなかったときは Error を出して true。次のビルドで写る）
        [[nodiscard]] bool TryWriteText(const std::filesystem::path& relativePath, std::string_view text) const;

        /// @brief 正本の文字を読む（無いか読めなければ std::nullopt。ログは出さない）。
        [[nodiscard]] std::optional<std::string> TryReadText(const std::filesystem::path& relativePath) const;

        /// @brief 正本にそのファイルがあるか。
        [[nodiscard]] bool Exists(const std::filesystem::path& relativePath) const;

    private:
        std::filesystem::path m_sourceRoot;
        std::filesystem::path m_copyRoot;
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
