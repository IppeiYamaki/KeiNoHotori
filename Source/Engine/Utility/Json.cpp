#include "Engine/Utility/Json.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <numeric>
#include <system_error>
#include <utility>
#include <vector>

#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 整数の値を double で正確に持てる上限（2^53）。WriteJson が、小数点なしで書くかを決めるのに使う。
        constexpr double kMaxExactIntegerAsDouble = 9007199254740992.0;

        /// @brief 対になっていないサロゲートを置き換える字（REPLACEMENT CHARACTER）。
        constexpr char32_t kReplacementCharacter = 0xFFFD;

        /// @brief Pretty のときの 1 段の字下げ。
        constexpr std::string_view kIndent = "  ";

        /// @brief 字の番号（Unicode のコードポイント）を UTF-8 にして out に足す。
        void AppendUtf8(std::string& out, char32_t codePoint) {
            if (codePoint < 0x80) {
                out.push_back(static_cast<char>(codePoint));
            }
            else if (codePoint < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
                out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
            }
            else if (codePoint < 0x10000) {
                out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
                out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
            }
            else {
                out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
                out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
            }
        }

        [[nodiscard]] bool IsJsonWhitespace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

        [[nodiscard]] bool IsDigit(char c) { return c >= '0' && c <= '9'; }

        /// @brief 16 進の 1 桁の値（16 進でなければ -1）。
        [[nodiscard]] int HexDigitValue(char c) {
            if (c >= '0' && c <= '9') {
                return c - '0';
            }
            if (c >= 'a' && c <= 'f') {
                return c - 'a' + 10;
            }
            if (c >= 'A' && c <= 'F') {
                return c - 'A' + 10;
            }
            return -1;
        }

        /// @brief このくらいまでの鍵の数のオブジェクトは、鍵の重なりを総当たりで確かめる（確保をしない）。
        constexpr std::size_t kSmallObjectSize = 16;

        /// @brief 読んだオブジェクトの重なった鍵を片付ける（後の値で置き換え、場所は最初の物。ほかの項目の順は変えない）。
        /// @note  鍵が多いときは、番号を鍵で並べて（stable_sort なので同じ鍵の中は元の順のまま）組にするので、鍵の数 × log で済む
        ///        （鍵ごとに線形に探すと、鍵の数の 2 乗になり、巨大な文で止まって見えるため）。
        void RemoveDuplicateKeys(JsonObject& members) {
            const std::size_t count = members.size();
            if (count < 2) {
                return;
            }
            std::vector<bool> isRemoved(count, false);
            bool hasDuplicate = false;
            if (count <= kSmallObjectSize) {
                for (std::size_t i = 1; i < count; ++i) {
                    for (std::size_t j = 0; j < i; ++j) {
                        if (!isRemoved[j] && members[j].m_key == members[i].m_key) {
                            members[j].m_value = std::move(members[i].m_value);
                            isRemoved[i] = true;
                            hasDuplicate = true;
                            break;
                        }
                    }
                }
            }
            else {
                std::vector<std::size_t> order(count);
                std::iota(order.begin(), order.end(), std::size_t{ 0 });
                std::stable_sort(order.begin(), order.end(), [&members](std::size_t a, std::size_t b) { return members[a].m_key < members[b].m_key; });
                for (std::size_t begin = 0; begin < count;) {
                    std::size_t end = begin + 1;
                    while (end < count && members[order[end]].m_key == members[order[begin]].m_key) {
                        ++end;
                    }
                    if (end - begin > 1) {
                        // 同じ鍵の組。最初の場所（一番小さい番号）に、最後の値（一番大きい番号）を入れ、ほかを消す
                        members[order[begin]].m_value = std::move(members[order[end - 1]].m_value);
                        for (std::size_t k = begin + 1; k < end; ++k) {
                            isRemoved[order[k]] = true;
                        }
                        hasDuplicate = true;
                    }
                    begin = end;
                }
            }
            if (!hasDuplicate) {
                return;
            }
            JsonObject kept;
            kept.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                if (!isRemoved[i]) {
                    kept.push_back(std::move(members[i]));
                }
            }
            members = std::move(kept);
        }

        /// @brief JSON の文を読む（再帰下降。位置と行と列を持つ）。
        class JsonParser final {
        public:
            explicit JsonParser(std::string_view text) : m_text(text) {}

            /// @brief 文の全部を 1 つの値として読む（頭の BOM と前後の空白を許し、値の後に文字が残れば誤り）。
            [[nodiscard]] std::optional<JsonValue> Parse(JsonParseError& outError) {
                constexpr std::string_view kBom = "\xEF\xBB\xBF";
                if (m_text.starts_with(kBom)) {
                    m_position = kBom.size();
                    m_lineStart = m_position;
                }
                JsonValue value;
                SkipWhitespace();
                if (!ParseValue(value, 0)) {
                    outError = m_error;
                    return std::nullopt;
                }
                SkipWhitespace();
                if (m_position < m_text.size()) {
                    Fail("unexpected text after the value");
                    outError = m_error;
                    return std::nullopt;
                }
                return value;
            }

        private:
            /// @brief 今の位置で失敗する（場所は今の位置。最初の失敗だけを覚える）。
            /// @return いつも false（return Fail(...) と書くため）
            bool Fail(std::string message) { return FailAt(m_position, std::move(message)); }

            /// @brief position の所で失敗する。
            bool FailAt(std::size_t position, std::string message) {
                if (!m_hasError) {
                    m_hasError = true;
                    m_error.m_line = m_line;
                    m_error.m_column = position - m_lineStart + 1;
                    m_error.m_message = std::move(message);
                }
                return false;
            }

            /// @brief 今の位置の文字で失敗する（文字が無ければ「終わり」）。
            bool FailUnexpected() {
                if (m_position >= m_text.size()) {
                    return Fail("unexpected end of text");
                }
                const unsigned char c = static_cast<unsigned char>(m_text[m_position]);
                if (c == '/') {
                    return Fail("comments are not allowed");
                }
                if (c >= 0x20 && c < 0x7F) {
                    return Fail(std::format("unexpected character '{}'", static_cast<char>(c)));
                }
                return Fail(std::format("unexpected character (0x{:02X})", static_cast<unsigned int>(c)));
            }

            void SkipWhitespace() {
                while (m_position < m_text.size() && IsJsonWhitespace(m_text[m_position])) {
                    if (m_text[m_position] == '\n') {
                        ++m_line;
                        m_lineStart = m_position + 1;
                    }
                    ++m_position;
                }
            }

            [[nodiscard]] bool Peek(char& outChar) const {
                if (m_position >= m_text.size()) {
                    return false;
                }
                outChar = m_text[m_position];
                return true;
            }

            bool ParseValue(JsonValue& out, std::size_t depth) {
                char c = '\0';
                if (!Peek(c)) {
                    return FailUnexpected();
                }
                switch (c) {
                case '{':
                    return ParseObject(out, depth);
                case '[':
                    return ParseArray(out, depth);
                case '"': {
                    std::string text;
                    if (!ParseString(text)) {
                        return false;
                    }
                    out = JsonValue(std::move(text));
                    return true;
                }
                case 't':
                    return ParseLiteral("true", JsonValue(true), out);
                case 'f':
                    return ParseLiteral("false", JsonValue(false), out);
                case 'n':
                    return ParseLiteral("null", JsonValue(nullptr), out);
                default:
                    if (c == '-' || IsDigit(c)) {
                        return ParseNumber(out);
                    }
                    return FailUnexpected();
                }
            }

            bool ParseLiteral(std::string_view literal, JsonValue value, JsonValue& out) {
                if (!m_text.substr(m_position).starts_with(literal)) {
                    return Fail("invalid literal (expected true, false or null)");
                }
                m_position += literal.size();
                out = std::move(value);
                return true;
            }

            bool ParseObject(JsonValue& out, std::size_t depth) {
                if (depth >= kJsonMaxDepth) {
                    return Fail(std::format("nesting is too deep (more than {})", kJsonMaxDepth));
                }
                ++m_position; // '{'
                JsonObject members;
                SkipWhitespace();
                char c = '\0';
                if (Peek(c) && c == '}') {
                    ++m_position;
                    out = JsonValue(std::move(members));
                    return true;
                }
                for (;;) {
                    SkipWhitespace();
                    if (!Peek(c)) {
                        return FailUnexpected();
                    }
                    if (c != '"') {
                        if (c == '}') {
                            return Fail("trailing comma is not allowed");
                        }
                        return Fail("expected a string key");
                    }
                    std::string key;
                    if (!ParseString(key)) {
                        return false;
                    }
                    SkipWhitespace();
                    if (!Peek(c) || c != ':') {
                        return Peek(c) ? Fail("expected ':' after the key") : FailUnexpected();
                    }
                    ++m_position;
                    SkipWhitespace();
                    JsonValue value;
                    if (!ParseValue(value, depth + 1)) {
                        return false;
                    }
                    members.push_back(JsonMember{ std::move(key), std::move(value) }); // 重なった鍵は、閉じるときに片付ける（後の物で置き換える）
                    SkipWhitespace();
                    if (!Peek(c)) {
                        return FailUnexpected();
                    }
                    if (c == ',') {
                        ++m_position;
                        continue;
                    }
                    if (c == '}') {
                        ++m_position;
                        RemoveDuplicateKeys(members);
                        out = JsonValue(std::move(members));
                        return true;
                    }
                    return Fail("expected ',' or '}' in the object");
                }
            }

            bool ParseArray(JsonValue& out, std::size_t depth) {
                if (depth >= kJsonMaxDepth) {
                    return Fail(std::format("nesting is too deep (more than {})", kJsonMaxDepth));
                }
                ++m_position; // '['
                JsonArray items;
                SkipWhitespace();
                char c = '\0';
                if (Peek(c) && c == ']') {
                    ++m_position;
                    out = JsonValue(std::move(items));
                    return true;
                }
                for (;;) {
                    SkipWhitespace();
                    if (Peek(c) && c == ']') {
                        return Fail("trailing comma is not allowed");
                    }
                    JsonValue value;
                    if (!ParseValue(value, depth + 1)) {
                        return false;
                    }
                    items.push_back(std::move(value));
                    SkipWhitespace();
                    if (!Peek(c)) {
                        return FailUnexpected();
                    }
                    if (c == ',') {
                        ++m_position;
                        continue;
                    }
                    if (c == ']') {
                        ++m_position;
                        out = JsonValue(std::move(items));
                        return true;
                    }
                    return Fail("expected ',' or ']' in the array");
                }
            }

            /// @brief 文字列（開きの " から）を読む。逃がし字を解き、\u のサロゲートの対は 1 つの字にする。
            bool ParseString(std::string& out) {
                ++m_position; // '"'
                for (;;) {
                    if (m_position >= m_text.size()) {
                        return Fail("the string is not closed");
                    }
                    const unsigned char c = static_cast<unsigned char>(m_text[m_position]);
                    if (c == '"') {
                        ++m_position;
                        return true;
                    }
                    if (c < 0x20) {
                        return Fail("control character in the string (use \\n, \\t or \\u00XX)");
                    }
                    if (c != '\\') {
                        out.push_back(static_cast<char>(c));
                        ++m_position;
                        continue;
                    }
                    // 逃がし字（失敗の場所は \ の所）
                    const std::size_t escapeStart = m_position;
                    if (m_position + 1 >= m_text.size()) {
                        return FailAt(escapeStart, "the string is not closed");
                    }
                    const char e = m_text[m_position + 1];
                    m_position += 2;
                    switch (e) {
                    case '"':
                        out.push_back('"');
                        break;
                    case '\\':
                        out.push_back('\\');
                        break;
                    case '/':
                        out.push_back('/');
                        break;
                    case 'b':
                        out.push_back('\b');
                        break;
                    case 'f':
                        out.push_back('\f');
                        break;
                    case 'n':
                        out.push_back('\n');
                        break;
                    case 'r':
                        out.push_back('\r');
                        break;
                    case 't':
                        out.push_back('\t');
                        break;
                    case 'u': {
                        char32_t codePoint = 0;
                        if (!ParseHex4(codePoint)) {
                            return FailAt(escapeStart, "invalid \\u escape (4 hex digits are required)");
                        }
                        if (codePoint >= 0xD800 && codePoint <= 0xDBFF) {
                            // 上位のサロゲート。続く \uXXXX が下位なら対にする。そうでなければ、この上位だけを U+FFFD にし、続く \u は次の周で
                            // 読み直す（上位が 2 つ続いた後の正しい対も、1 つの字になる。WideToUtf8 と同じ扱い）
                            char32_t low = 0;
                            const std::size_t lowStart = m_position;
                            if (m_text.substr(m_position).starts_with("\\u")) {
                                m_position += 2;
                                if (!ParseHex4(low)) {
                                    return FailAt(lowStart, "invalid \\u escape (4 hex digits are required)");
                                }
                            }
                            if (low >= 0xDC00 && low <= 0xDFFF) {
                                codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
                            }
                            else {
                                m_position = lowStart;
                                codePoint = kReplacementCharacter;
                            }
                        }
                        else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF) {
                            codePoint = kReplacementCharacter; // 下位だけのサロゲート
                        }
                        AppendUtf8(out, codePoint);
                        break;
                    }
                    default:
                        return FailAt(escapeStart, "invalid escape sequence");
                    }
                }
            }

            /// @brief \u の後の 4 桁の 16 進を読む（今の位置から）。
            bool ParseHex4(char32_t& outValue) {
                if (m_position + 4 > m_text.size()) {
                    return false;
                }
                char32_t value = 0;
                for (std::size_t i = 0; i < 4; ++i) {
                    const int digit = HexDigitValue(m_text[m_position + i]);
                    if (digit < 0) {
                        return false;
                    }
                    value = (value << 4) | static_cast<char32_t>(digit);
                }
                m_position += 4;
                outValue = value;
                return true;
            }

            /// @brief 数を読む（JSON の文法で区切ってから std::from_chars で double にする）。
            bool ParseNumber(JsonValue& out) {
                const std::size_t start = m_position;
                std::size_t p = m_position;
                const auto at = [this](std::size_t index) -> char { return index < m_text.size() ? m_text[index] : '\0'; };
                if (at(p) == '-') {
                    ++p;
                }
                if (at(p) == '0') {
                    ++p;
                }
                else if (IsDigit(at(p))) {
                    while (IsDigit(at(p))) {
                        ++p;
                    }
                }
                else {
                    return FailAt(start, "invalid number");
                }
                if (at(p) == '.') {
                    ++p;
                    if (!IsDigit(at(p))) {
                        return FailAt(start, "invalid number (digits are required after '.')");
                    }
                    while (IsDigit(at(p))) {
                        ++p;
                    }
                }
                if (at(p) == 'e' || at(p) == 'E') {
                    ++p;
                    if (at(p) == '+' || at(p) == '-') {
                        ++p;
                    }
                    if (!IsDigit(at(p))) {
                        return FailAt(start, "invalid number (digits are required in the exponent)");
                    }
                    while (IsDigit(at(p))) {
                        ++p;
                    }
                }
                // 数の直後に数字や '.' が続く形（"01"、"1.2.3"）は、ここで止まり、呼んだ側が「',' が要る」などの誤りにする
                double value = 0.0;
                const char* first = m_text.data() + start;
                const char* last = m_text.data() + p;
                const std::from_chars_result result = std::from_chars(first, last, value, std::chars_format::general);
                if (result.ec == std::errc::result_out_of_range) {
                    return FailAt(start, "number is out of range");
                }
                if (result.ec != std::errc() || result.ptr != last || !std::isfinite(value)) {
                    return FailAt(start, "invalid number");
                }
                m_position = p;
                out = JsonValue(value);
                return true;
            }

            std::string_view m_text;
            std::size_t m_position = 0;
            std::size_t m_line = 1;
            std::size_t m_lineStart = 0; ///< 今の行の最初のバイトの位置（列を数える）
            bool m_hasError = false;
            JsonParseError m_error;
        };

        /// @brief JSON の文を書く。
        class JsonWriter final {
        public:
            explicit JsonWriter(JsonWriteStyle style) : m_isPretty(style == JsonWriteStyle::Pretty) {}

            [[nodiscard]] std::string Write(const JsonValue& value) {
                std::string out;
                WriteValue(out, value, 0);
                if (m_isPretty) {
                    out.push_back('\n');
                }
                return out;
            }

        private:
            void WriteIndent(std::string& out, std::size_t depth) const {
                if (!m_isPretty) {
                    return;
                }
                for (std::size_t i = 0; i < depth; ++i) {
                    out += kIndent;
                }
            }

            void WriteNewLine(std::string& out) const {
                if (m_isPretty) {
                    out.push_back('\n');
                }
            }

            static void WriteNumber(std::string& out, double value) {
                std::array<char, 64> buffer{};
                std::to_chars_result result{};
                if (!std::isfinite(value)) {
                    out += "null"; // コンストラクタが null にしているので来ないが、念のため（JSON に書けない）
                    return;
                }
                if (std::trunc(value) == value && std::fabs(value) < kMaxExactIntegerAsDouble && !(value == 0.0 && std::signbit(value))) {
                    result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), static_cast<long long>(value));
                }
                else {
                    result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value); // 最短の往復（-0 は "-0"、大きい数は指数）
                }
                ENGINE_ASSERT(result.ec == std::errc(), "std::to_chars failed for a double.");
                out.append(buffer.data(), result.ptr);
            }

            static void WriteString(std::string& out, std::string_view text) {
                out.push_back('"');
                for (const char c : text) {
                    const unsigned char u = static_cast<unsigned char>(c);
                    switch (c) {
                    case '"':
                        out += "\\\"";
                        break;
                    case '\\':
                        out += "\\\\";
                        break;
                    case '\n':
                        out += "\\n";
                        break;
                    case '\r':
                        out += "\\r";
                        break;
                    case '\t':
                        out += "\\t";
                        break;
                    case '\b':
                        out += "\\b";
                        break;
                    case '\f':
                        out += "\\f";
                        break;
                    default:
                        if (u < 0x20) {
                            out += std::format("\\u{:04X}", static_cast<unsigned int>(u));
                        }
                        else {
                            out.push_back(c); // UTF-8 のバイトと '/' はそのまま
                        }
                        break;
                    }
                }
                out.push_back('"');
            }

            void WriteValue(std::string& out, const JsonValue& value, std::size_t depth) {
                switch (value.GetType()) {
                case JsonType::Null:
                    out += "null";
                    break;
                case JsonType::Bool:
                    out += value.GetBool() ? "true" : "false";
                    break;
                case JsonType::Number:
                    WriteNumber(out, value.GetNumber());
                    break;
                case JsonType::String:
                    WriteString(out, value.GetString());
                    break;
                case JsonType::Array: {
                    const JsonArray& array = *value.FindArray();
                    if (array.empty()) {
                        out += "[]";
                        break;
                    }
                    out.push_back('[');
                    WriteNewLine(out);
                    for (std::size_t i = 0; i < array.size(); ++i) {
                        WriteIndent(out, depth + 1);
                        WriteValue(out, array[i], depth + 1);
                        if (i + 1 < array.size()) {
                            out.push_back(',');
                        }
                        WriteNewLine(out);
                    }
                    WriteIndent(out, depth);
                    out.push_back(']');
                    break;
                }
                case JsonType::Object: {
                    const JsonObject& object = *value.FindObject();
                    if (object.empty()) {
                        out += "{}";
                        break;
                    }
                    out.push_back('{');
                    WriteNewLine(out);
                    for (std::size_t i = 0; i < object.size(); ++i) {
                        WriteIndent(out, depth + 1);
                        WriteString(out, object[i].m_key);
                        out += m_isPretty ? ": " : ":";
                        WriteValue(out, object[i].m_value, depth + 1);
                        if (i + 1 < object.size()) {
                            out.push_back(',');
                        }
                        WriteNewLine(out);
                    }
                    WriteIndent(out, depth);
                    out.push_back('}');
                    break;
                }
                }
            }

            bool m_isPretty = true;
        };
    } // namespace

    // 特殊メンバ関数は、JsonMember がそろったここで定義する（variant の中の vector<JsonValue> と vector<JsonMember> のため）
    JsonValue::JsonValue() = default;
    JsonValue::~JsonValue() = default;
    JsonValue::JsonValue(const JsonValue& other) = default;
    JsonValue::JsonValue(JsonValue&& other) noexcept = default;

    // 代入は、先に写して（ムーブなら取り出して）から置く。other が自分の子でも、壊れた所を読まない（variant の既定の代入は、型が違えば先に自分の値を壊し、
    // vector の代入も先に自分の要素を壊すことがあるため。例: root = std::move(*root.Find("data"))）
    JsonValue& JsonValue::operator=(const JsonValue& other) {
        if (this != &other) {
            auto copied = other.m_value;
            m_value = std::move(copied);
        }
        return *this;
    }

    JsonValue& JsonValue::operator=(JsonValue&& other) noexcept {
        if (this != &other) {
            auto taken = std::move(other.m_value);
            m_value = std::move(taken);
        }
        return *this;
    }

    JsonValue::JsonValue(std::nullptr_t) : m_value(nullptr) {}

    JsonValue::JsonValue(bool value, BoolTag) : m_value(value) {}

    JsonValue::JsonValue(double value, NumberTag) {
        if (!std::isfinite(value)) {
            ENGINE_ASSERT(false, "A JSON number must be finite (NaN and infinity cannot be written). The value becomes null.");
            m_value = nullptr;
            return;
        }
        m_value = value;
    }

    void JsonValue::AssertIntegerIsExact([[maybe_unused]] bool isExact) {
        ENGINE_ASSERT(isExact, "An integer larger than 2^53 is rounded in a JSON number (use a string for such an ID).");
    }

    JsonValue::JsonValue(std::string value) : m_value(std::move(value)) {}

    JsonValue::JsonValue(std::string_view value) : m_value(std::string(value)) {}

    JsonValue::JsonValue(const char* value) {
        if (value == nullptr) {
            m_value = nullptr;
            return;
        }
        m_value = std::string(value);
    }

    JsonValue::JsonValue(JsonArray value) : m_value(std::move(value)) {}

    JsonValue::JsonValue(JsonObject value) : m_value(std::move(value)) {}

    JsonValue JsonValue::MakeArray() { return JsonValue(JsonArray()); }

    JsonValue JsonValue::MakeObject() { return JsonValue(JsonObject()); }

    bool JsonValue::GetBool(bool fallback) const {
        const bool* value = std::get_if<bool>(&m_value);
        return value != nullptr ? *value : fallback;
    }

    double JsonValue::GetNumber(double fallback) const {
        const double* value = std::get_if<double>(&m_value);
        return value != nullptr ? *value : fallback;
    }

    int JsonValue::GetInt(int fallback) const {
        const double* value = std::get_if<double>(&m_value);
        if (value == nullptr || std::trunc(*value) != *value || *value < static_cast<double>(std::numeric_limits<int>::min()) || *value > static_cast<double>(std::numeric_limits<int>::max())) {
            return fallback;
        }
        return static_cast<int>(*value);
    }

    std::string_view JsonValue::GetString(std::string_view fallback) const {
        const std::string* value = std::get_if<std::string>(&m_value);
        return value != nullptr ? std::string_view(*value) : fallback;
    }

    std::size_t JsonValue::GetSize() const {
        if (const JsonArray* array = std::get_if<JsonArray>(&m_value)) {
            return array->size();
        }
        if (const JsonObject* object = std::get_if<JsonObject>(&m_value)) {
            return object->size();
        }
        return 0;
    }

    JsonValue& JsonValue::Add(JsonValue value) {
        JsonArray* array = std::get_if<JsonArray>(&m_value);
        if (array == nullptr) {
            ENGINE_ASSERT(false, "JsonValue::Add is called on a value that is not an array.");
            return *this;
        }
        array->push_back(std::move(value));
        return *this;
    }

    const JsonValue* JsonValue::At(std::size_t index) const {
        const JsonArray* array = std::get_if<JsonArray>(&m_value);
        if (array == nullptr || index >= array->size()) {
            return nullptr;
        }
        return &(*array)[index];
    }

    JsonValue* JsonValue::At(std::size_t index) {
        JsonArray* array = std::get_if<JsonArray>(&m_value);
        if (array == nullptr || index >= array->size()) {
            return nullptr;
        }
        return &(*array)[index];
    }

    const JsonArray* JsonValue::FindArray() const { return std::get_if<JsonArray>(&m_value); }

    JsonValue& JsonValue::Set(std::string_view key, JsonValue value) {
        JsonObject* object = std::get_if<JsonObject>(&m_value);
        if (object == nullptr) {
            ENGINE_ASSERT(false, "JsonValue::Set is called on a value that is not an object.");
            return *this;
        }
        const auto found = std::ranges::find_if(*object, [key](const JsonMember& member) { return member.m_key == key; });
        if (found != object->end()) {
            found->m_value = std::move(value);
            return *this;
        }
        object->push_back(JsonMember{ std::string(key), std::move(value) });
        return *this;
    }

    const JsonValue* JsonValue::Find(std::string_view key) const {
        const JsonObject* object = std::get_if<JsonObject>(&m_value);
        if (object == nullptr) {
            return nullptr;
        }
        const auto found = std::ranges::find_if(*object, [key](const JsonMember& member) { return member.m_key == key; });
        return found != object->end() ? &found->m_value : nullptr;
    }

    JsonValue* JsonValue::Find(std::string_view key) {
        JsonObject* object = std::get_if<JsonObject>(&m_value);
        if (object == nullptr) {
            return nullptr;
        }
        const auto found = std::ranges::find_if(*object, [key](const JsonMember& member) { return member.m_key == key; });
        return found != object->end() ? &found->m_value : nullptr;
    }

    bool JsonValue::Remove(std::string_view key) {
        JsonObject* object = std::get_if<JsonObject>(&m_value);
        if (object == nullptr) {
            return false;
        }
        const auto found = std::ranges::find_if(*object, [key](const JsonMember& member) { return member.m_key == key; });
        if (found == object->end()) {
            return false;
        }
        object->erase(found);
        return true;
    }

    const JsonObject* JsonValue::FindObject() const { return std::get_if<JsonObject>(&m_value); }

    bool JsonValue::GetMemberBool(std::string_view key, bool fallback) const {
        const JsonValue* value = Find(key);
        return value != nullptr ? value->GetBool(fallback) : fallback;
    }

    double JsonValue::GetMemberNumber(std::string_view key, double fallback) const {
        const JsonValue* value = Find(key);
        return value != nullptr ? value->GetNumber(fallback) : fallback;
    }

    int JsonValue::GetMemberInt(std::string_view key, int fallback) const {
        const JsonValue* value = Find(key);
        return value != nullptr ? value->GetInt(fallback) : fallback;
    }

    std::string_view JsonValue::GetMemberString(std::string_view key, std::string_view fallback) const {
        const JsonValue* value = Find(key);
        return value != nullptr ? value->GetString(fallback) : fallback;
    }

    bool JsonValue::operator==(const JsonValue& other) const { return m_value == other.m_value; }

    std::optional<JsonValue> TryParseJson(std::string_view text, JsonParseError* outError) {
        JsonParseError error;
        JsonParser parser(text);
        std::optional<JsonValue> value = parser.Parse(error);
        if (!value && outError != nullptr) {
            *outError = std::move(error);
        }
        return value;
    }

    std::string DescribeJsonParseError(const JsonParseError& error) { return std::format("line {}, column {}: {}", error.m_line, error.m_column, error.m_message); }

    std::string WriteJson(const JsonValue& value, JsonWriteStyle style) {
        JsonWriter writer(style);
        return writer.Write(value);
    }
} // namespace Engine
