#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace Engine {
    /// @brief base64（RFC 4648 の標準の字の表。`+` と `/`、終わりの `=` の詰め物）の文字列を、バイトの列に解く（glTF の `data:` の URI 用。8f の ①）。
    /// @param text base64 の文字列（空白と改行は許さない。`data:...;base64,` の頭は呼ぶ側が外す）
    /// @return 解いたバイトの列（空の文字列は空の列）。長さが 4 の倍数でない、表に無い字がある、`=` が終わり以外にある、詰め物の前の余りのビットが 0 でない、
    ///         のどれかなら std::nullopt（ログは出さない。呼ぶ側が、どの URI かと一緒に出す）
    [[nodiscard]] std::optional<std::vector<std::uint8_t>> TryDecodeBase64(std::string_view text);
} // namespace Engine
