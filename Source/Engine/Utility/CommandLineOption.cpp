#include "Engine/Utility/CommandLineOption.h"

#if ENGINE_DEBUG_TOOLS

#include <format>

#include "Engine/Utility/StringConvert.h"

namespace Engine {
    std::optional<std::wstring> TryFindCommandLineOption(std::span<const std::wstring> arguments, std::wstring_view name, std::string* error) {
        const std::wstring prefix = L"--" + std::wstring(name);
        std::optional<std::wstring> found;
        for (const std::wstring& argument : arguments) {
            if (!argument.starts_with(prefix)) {
                continue;
            }
            const std::wstring_view rest = std::wstring_view(argument).substr(prefix.size());
            // --scene2=... のような、名前が長い別の引数は見ない（= か終わりが続くときだけ、この名前の引数にする）
            if (!rest.empty() && rest.front() != L'=') {
                continue;
            }
            const std::string label = WideToUtf8(prefix);
            if (rest.empty()) {
                if (error != nullptr) {
                    *error = std::format("{} needs a value (write {}=<value>).", label, label);
                }
                return std::nullopt;
            }
            if (found.has_value()) {
                if (error != nullptr) {
                    *error = std::format("{} is given more than once.", label);
                }
                return std::nullopt;
            }
            const std::wstring_view value = rest.substr(1);
            if (value.empty()) {
                if (error != nullptr) {
                    *error = std::format("{} has an empty value.", label);
                }
                return std::nullopt;
            }
            found = std::wstring(value);
        }
        return found;
    }
} // namespace Engine

#endif
