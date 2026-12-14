#pragma once

#if ENGINE_DEBUG_TOOLS

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Engine {
    /// @brief 起動の引数の列から、--<名前>=<値> の形の値を 1 つ引く（例: --scene=DemoScene）。
    /// @param arguments 起動の引数（実行ファイルの名前を除いた物）
    /// @param name      引く名前（-- と = を除いた物。例: L"scene"）
    /// @param error     形の誤りの文の書く先（nullptr 可。誤りが無ければ触らない）
    /// @return 値。その名前の引数が無いときと、形が誤っているとき（= が無い、値が空、2 回ある）は std::nullopt（誤りのときだけ error に書く）
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（起動の Scene を選ぶ --scene=<名前> などの、開発の道具の引数を読む。Release は引数を読まない）。
    ///        名前は大文字と小文字を区別する。ほかの名前の引数は見ない。
    [[nodiscard]] std::optional<std::wstring> TryFindCommandLineOption(std::span<const std::wstring> arguments, std::wstring_view name, std::string* error);
} // namespace Engine

#endif
