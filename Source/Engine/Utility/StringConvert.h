#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Engine {
    /// @brief UTF-16 の文字列を UTF-8 にする（PMX の名前とパスのログ用。PLT-WIN-002 の 1 つの変換）。
    /// @return 対になっていないサロゲートは U+FFFD にする（例外を投げない。CPP-ERR-001）。長さが INT_MAX を超えたら空
    [[nodiscard]] std::string WideToUtf8(std::wstring_view text);

    /// @brief パスを UTF-8 の文字列にする（ログや UTF-8 を受けるライブラリに渡すとき用。PLT-WIN-002）。
    /// @note  path::string() は ANSI のコードページに変換して日本語を壊すので使わない。path::u8string() も、対になっていない
    ///        サロゲートで例外を投げるので使わない（WideToUtf8 を通し、U+FFFD にする）。
    [[nodiscard]] inline std::string PathToUtf8(const std::filesystem::path& path) { return WideToUtf8(path.native()); }

    /// @brief UTF-8 の文字列からパスを作る（.mtl と PMX に書かれたパス用）。
    /// @return 空なら空の path。正しい UTF-8 でないか、長さが INT_MAX を超えたら std::nullopt
    ///         （path(u8string) は例外を投げるので使わない。CPP-ERR-001）
    [[nodiscard]] std::optional<std::filesystem::path> TryUtf8ToPath(std::string_view utf8);

    /// @brief UTF-8 の文字列を cp932（Shift-JIS の Windows の形）のバイト列にする（VMD の名前と照合する骨の名前用）。
    /// @return 空なら空。正しい UTF-8 でないか、cp932 に無い字がある（置き換えの「?」が出た。簡体字、波ダッシュ U+301C、¥ U+00A5 など）か、
    ///         長さが INT_MAX を超えたら std::nullopt（「?」どうしで偽の一致を作らないため）
    /// @note  近い字への置き換え（¥ を \ にするなど）はしない（WC_NO_BEST_FIT_CHARS）。
    [[nodiscard]] std::optional<std::string> TryUtf8ToCp932(std::string_view utf8);

    /// @brief UTF-16 の文字列を、字の番号（Unicode のコードポイント）の列にする（画面の字の UiText が、字ごとに字形を引くのに使う）。
    /// @return サロゲートの対は 1 つの字（U+10000 以上）にする。対になっていないサロゲートは U+FFFD にする（失敗しない。CPP-ERR-001）
    [[nodiscard]] std::u32string DecodeUtf16(std::wstring_view text);

    /// @brief cp932 のバイト列を UTF-8 にする（VMD の名前のログと表示用。UTF-8 にするのは WideToUtf8 のまま。PLT-WIN-002）。
    /// @return 空なら空。途中で切れた 2 バイトの字は「・」（U+30FB）になる（失敗しない）。長さが INT_MAX を超えたら空
    [[nodiscard]] std::string Cp932ToUtf8(std::string_view cp932);
} // namespace Engine
