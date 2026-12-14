#pragma once

#include <string_view>

/// @brief ゲームの名前と版（8i）。窓の題名（Source/Main.cpp）、設定とセーブの置き場所の名前（%LOCALAPPDATA%\<kGameName>。8b）、
///        配る物の名前（Tools/Package/Package-Release.ps1 が、ここの 3 つの行を読んで <kGameName>_<kGameVersion>.zip と <kGameName>.exe を作る）に使う。
/// @note  台本は、行の頭から書いた形（inline constexpr wchar_t kGame…[] = L"…";。\ と " を含まない字）を正規表現で読むので、形を変えるときは
///        台本も直す（FW12-AST-002）。名前ごとに 1 行だけ書く（コメントや #if で同じ名前の行を残さない。台本は 1 行でなければ止まる）。
namespace GameVersion {
    /// @brief ファイルとフォルダの名前（設定とセーブの置き場所、zip、配る exe）。英数字と _ - . だけで、. で始めず . で終えない
    ///        （下の static_assert と台本で確かめる）。題名が決まるまでは、リポジトリの名前（F1）。
    inline constexpr wchar_t kGameName[] = L"DirectX12_Game01";

    /// @brief 窓の題名（日本語も使える。TitleScene の題にも出す）。題名が決まるまでは、リポジトリの名前（F1）。
    inline constexpr wchar_t kGameTitle[] = L"DirectX12_Game01";

    /// @brief 版（配る物の名前と README.txt に出る）。kGameName と同じ字の決まり。配る物を作り直すたびに上げる。
    inline constexpr wchar_t kGameVersion[] = L"0.1.0";

    /// @brief 全画面（枠なし）で始めるのを既定にするか（Source/Main.cpp が読む。settings.json が無いときと、その項目が無いときだけ使う）。
    inline constexpr bool kIsFullscreenByDefault = true;

    /// @brief ファイルとフォルダの名前に使えるか（空でなく、英数字と _ - . だけで、. で始まらず . で終わらない。Windows は名前の終わりの . を落とすため）。
    [[nodiscard]] constexpr bool IsFileNameSafe(std::wstring_view text) {
        if (text.empty() || text.front() == L'.' || text.back() == L'.') {
            return false;
        }
        for (const wchar_t c : text) {
            const bool isAlphaNumeric = (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
            if (!isAlphaNumeric && c != L'_' && c != L'-' && c != L'.') {
                return false;
            }
        }
        return true;
    }

    static_assert(IsFileNameSafe(kGameName), "kGameName には英数字と _ - . だけを使い、. で始めず . で終えない（ファイルとフォルダの名前になるため）");
    static_assert(IsFileNameSafe(kGameVersion), "kGameVersion には英数字と _ - . だけを使い、. で始めず . で終えない（ファイルの名前になるため）");
} // namespace GameVersion
