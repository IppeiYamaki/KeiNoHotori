#include "Engine/Utility/CodeLiteral.h"

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <charconv>
#include <cmath>
#include <string>

#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        constexpr float kDegreeRoundingScale = 10000.0f; ///< コピーする度を 1e-4 で丸める（ToDegrees(ToRadians(1)) が 0.99999994 になるため）

        /// @brief 度を 1e-4 で丸める。
        [[nodiscard]] float RoundDegrees(float degrees) { return std::round(degrees * kDegreeRoundingScale) / kDegreeRoundingScale; }

        /// @brief 丸めた度を、Engine::Math::ToRadians( で包んだ式にする。
        [[nodiscard]] std::string ToRadiansExpression(float roundedDegrees) { return "Engine::Math::ToRadians(" + ToCodeLiteral(roundedDegrees) + ")"; }
    } // namespace

    std::string ToCodeLiteral(float value) {
        if (std::isnan(value)) {
            return "std::numeric_limits<float>::quiet_NaN()";
        }
        if (std::isinf(value)) {
            return value > 0.0f ? "std::numeric_limits<float>::infinity()" : "-std::numeric_limits<float>::infinity()";
        }
        if (value == 0.0f) {
            // -0 も 0.0f にする（貼ったコードで符号が意味を持つことは無い）
            return "0.0f";
        }

        // 精度を指定しない to_chars は、読み戻すと同じ値になる最短の桁を書く（固定と指数の短い方）
        std::array<char, 32> buffer{};
        const std::to_chars_result result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
        std::string literal(buffer.data(), result.ptr);
        // 小数点も指数も無いと 5f になり、C++ のリテラルにならないので .0 を足す
        if (literal.find_first_of(".e") == std::string::npos) {
            literal += ".0";
        }
        literal += 'f';
        return literal;
    }

    std::string ToCodeLiteral(const Vector2& value) { return "Engine::Vector2(" + ToCodeLiteral(value.x) + ", " + ToCodeLiteral(value.y) + ")"; }

    std::string ToCodeLiteral(const Vector3& value) {
        return "Engine::Vector3(" + ToCodeLiteral(value.x) + ", " + ToCodeLiteral(value.y) + ", " + ToCodeLiteral(value.z) + ")";
    }

    std::string ToCodeLiteral(const Vector4& value) {
        return "Engine::Vector4(" + ToCodeLiteral(value.x) + ", " + ToCodeLiteral(value.y) + ", " + ToCodeLiteral(value.z) + ", " + ToCodeLiteral(value.w) + ")";
    }

    std::string ToCodeLiteral(bool value) { return value ? "true" : "false"; }

    std::string ToCodeLiteral(std::uint32_t value) { return std::to_string(value) + 'u'; }

    std::string ToWideStringCodeLiteral(std::wstring_view text) {
        std::wstring escaped;
        escaped.reserve(text.size());
        for (const wchar_t character : text) {
            switch (character) {
            case L'\\':
                escaped += L"\\\\";
                break;
            case L'"':
                escaped += L"\\\"";
                break;
            case L'\n':
                escaped += L"\\n";
                break;
            case L'\r':
                escaped += L"\\r";
                break;
            case L'\t':
                escaped += L"\\t";
                break;
            default:
                if (character < 0x20 || character == 0x7F) {
                    // 8 進の逃がしは 3 桁までしか続けて読まれないので、後ろに数字が続いても字が変わらない
                    const unsigned int value = static_cast<unsigned int>(character);
                    escaped += L'\\';
                    escaped += static_cast<wchar_t>(L'0' + ((value >> 6) & 7));
                    escaped += static_cast<wchar_t>(L'0' + ((value >> 3) & 7));
                    escaped += static_cast<wchar_t>(L'0' + (value & 7));
                }
                else {
                    escaped += character;
                }
                break;
            }
        }
        // 対になっていないサロゲートは、UTF-8 にするときに U+FFFD になる
        return "L\"" + WideToUtf8(escaped) + "\"";
    }

    std::string ToDegreeCodeLiteral(float degrees) { return ToRadiansExpression(RoundDegrees(degrees)); }

    std::string ToAngleCodeLiteral(float radians) {
        const float degrees = RoundDegrees(Math::ToDegrees(radians));
        // 丸めた度から作り直して同じ値になるときだけ度で書く（ならない値を度で書くと、貼ったときに値が変わる）
        if (std::isfinite(radians) && Math::ToRadians(degrees) == radians) {
            return ToRadiansExpression(degrees);
        }
        return ToCodeLiteral(radians);
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
