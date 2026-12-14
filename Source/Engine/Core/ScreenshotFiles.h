#pragma once

#include <ctime>
#include <filesystem>
#include <optional>
#include <string>

namespace Engine {
    /// @brief スクリーンショットの自動の名前を作る（Screenshot_YYYYMMDD_HHMMSS_mmm.png）。
    /// @param localTime    ローカル時刻
    /// @param milliseconds 秒の中のミリ秒（0〜999。範囲の外はアサート）
    /// @return ファイルの名前（フォルダを含まない）
    [[nodiscard]] std::string MakeScreenshotFileName(const std::tm& localTime, int milliseconds);

    /// @brief 今のローカル時刻で MakeScreenshotFileName の名前を作る。
    /// @return ファイルの名前（フォルダを含まない）
    [[nodiscard]] std::string MakeScreenshotFileNameNow();

    /// @brief 同じ名前のファイルが無いパスを返す。無ければ path のまま、あれば拡張子の前に _2、_3 … _99 を付けた最初の空いた名前。
    /// @param path 使いたいパス（フォルダを調べられないときも、その名前は使えないとみなす）
    /// @return 空いた名前が無ければ std::nullopt（呼ぶ側が Error を出す）
    [[nodiscard]] std::optional<std::filesystem::path> TryMakeUnusedPath(const std::filesystem::path& path);
} // namespace Engine
