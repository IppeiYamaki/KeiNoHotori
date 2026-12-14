#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace Engine {
    /// @brief ファイルを丸ごと読む（バイトのまま。改行も文字コードも変えない）。
    /// @param path 読むファイル
    /// @return 開けないか読めなければ std::nullopt（ログは出さない。何のファイルかを知っている呼んだ側が出す）。
    ///         空のファイルは、空の中身を返す
    /// @note  中身は文字とは限らない（シェーダーのバイトコードも読む）。std::string にしているのは、
    ///        文字として読む側（OBJ）が reinterpret_cast なしで std::string_view にできるため
    [[nodiscard]] std::optional<std::string> TryReadFile(const std::filesystem::path& path);
} // namespace Engine
