#pragma once

#include <filesystem>
#include <optional>

namespace Engine {
    /// @brief 利用者ごとのローカルのアプリのフォルダ（%LOCALAPPDATA%。SHGetKnownFolderPath(FOLDERID_LocalAppData)）。
    /// @return 引けなければ std::nullopt（Warn を出す）
    /// @note  Source/Main.cpp が、この下の <ゲームの名前>（Game の GameVersion::kGameName）を ApplicationSettings::m_userDataDirectory にする（設定とセーブの置き場所。FW12-SAV-002）。
    [[nodiscard]] std::optional<std::filesystem::path> TryGetLocalAppDataFolder();

    /// @brief フォルダをエクスプローラーで開く（ShellExecuteW。Release にもある汎用の口で、見本の GameMain は「デバッグ」の窓の「保存」の
    ///        「フォルダを開く」で使う。Game が設定の画面などから使ってもよい）。
    /// @return フォルダが無いか、開けなければ false（Warn を出す）
    /// @note  COM を初期化した主のスレッドから呼ぶ。
    [[nodiscard]] bool TryOpenFolderInShell(const std::filesystem::path& folder);
} // namespace Engine
