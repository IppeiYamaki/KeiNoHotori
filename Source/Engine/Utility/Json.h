#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Engine {
    class JsonValue;
    struct JsonMember;

    /// @brief JSON の配列（値の並び）。
    using JsonArray = std::vector<JsonValue>;

    /// @brief JSON のオブジェクト（鍵と値の並び。書いた順を保つため、map でなく vector に並べる。鍵の探しは線形）。
    using JsonObject = std::vector<JsonMember>;

    /// @brief JSON の値の種類。
    enum class JsonType : std::uint8_t {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    /// @brief JSON の値（null / bool / 数 / 文字列 / 配列 / オブジェクト）。設定・セーブ・入力の割り当て・glTF の読み書きに使う（8b）。
    /// @note  数は double だけ（2^53 を超える整数は丸まる。ID に使うなら文字列で持つ）。文字列は UTF-8（正しさは確かめず、バイトのまま持つ）。
    ///        オブジェクトは書いた順を保つ（WriteJson は入れた順に書く）。
    ///        読む口（GetBool、GetMemberBool など）は、型が違えば fallback を返して止まらない。無ければ nullptr を返す口は Find（Find(key)、
    ///        FindArray、FindObject）と At(index)。書く口（Add、Set）は、型が違えばアサートし、何もしない。
    ///        返す string_view とポインタは、その JsonValue が生きていて、書き換えていない間だけ有効（一時の JsonValue から取って持ち続けない）。
    ///        1 引数のコンストラクタは explicit にしない（Set と Add に値をそのまま渡すため。CPP-CLS-005 から外れる）。その代わり、bool の版は
    ///        ちょうど bool だけを受け（列挙、ポインタ、bool に変わるクラスが黙って true になるのを止める）、文字の型（char など）は数にしない（= delete）。
    ///        配列とオブジェクトは自分の型（JsonValue）を含む vector なので、コピー・ムーブ・デストラクタは Json.cpp で定義する
    ///        （ヘッダの中で variant の特殊メンバが不完全な型で実体化しないように）。代入は、自分の子を代入しても壊れない形にしてある
    ///        （variant と vector の既定の代入は、先に自分を壊してから読むことがある）。
    class JsonValue final {
    public:
        JsonValue();
        ~JsonValue();
        JsonValue(const JsonValue& other);
        JsonValue(JsonValue&& other) noexcept;
        JsonValue& operator=(const JsonValue& other);
        JsonValue& operator=(JsonValue&& other) noexcept;

        /// @brief null の値。
        JsonValue(std::nullptr_t);

        /// @brief bool の値（ちょうど bool だけ。列挙、ポインタ、bool に変わるクラスは受けない。受けるなら static_cast<bool> にして渡す）。
        template <std::same_as<bool> T>
        JsonValue(T value) : JsonValue(static_cast<bool>(value), BoolTag{}) {}

        /// @brief 数の値（有限でない値はアサートし、null にする。JSON に NaN と無限大は書けない）。
        template <std::floating_point T>
        JsonValue(T value) : JsonValue(static_cast<double>(value), NumberTag{}) {}

        /// @brief 数の値（整数。大きさが 2^53 を超える値はアサートする（double に丸まる））。bool と文字の型は受けない（bool の版と、下の = delete）。
        template <std::integral T>
            requires(!std::same_as<T, bool>)
        JsonValue(T value) : JsonValue(static_cast<double>(value), NumberTag{}) {
            // double にした後の値では見ない（2^53 + 1 は 2^53 に丸まり、範囲の中に見える）。整数のまま比べる
            AssertIntegerIsExact(std::cmp_less_equal(value, kMaxExactInteger) && std::cmp_greater_equal(value, -kMaxExactInteger));
        }

        /// @brief 文字の型は数にしない（'a' を 97 にしない。1 字の文字列にするなら std::string(1, c) にして渡す）。
        JsonValue(char) = delete;
        JsonValue(char8_t) = delete;
        JsonValue(char16_t) = delete;
        JsonValue(char32_t) = delete;
        JsonValue(wchar_t) = delete;

        /// @brief 文字列の値（UTF-8。写す）。
        JsonValue(std::string value);
        JsonValue(std::string_view value);
        JsonValue(const char* value); ///< nullptr は null の値

        /// @brief 配列の値（ムーブで受ける）。
        JsonValue(JsonArray value);

        /// @brief オブジェクトの値（ムーブで受ける。鍵の重なりは確かめない）。
        JsonValue(JsonObject value);

        /// @brief 空の配列。
        [[nodiscard]] static JsonValue MakeArray();

        /// @brief 空のオブジェクト。
        [[nodiscard]] static JsonValue MakeObject();

        [[nodiscard]] JsonType GetType() const { return static_cast<JsonType>(m_value.index()); }
        [[nodiscard]] bool IsNull() const { return GetType() == JsonType::Null; }
        [[nodiscard]] bool IsBool() const { return GetType() == JsonType::Bool; }
        [[nodiscard]] bool IsNumber() const { return GetType() == JsonType::Number; }
        [[nodiscard]] bool IsString() const { return GetType() == JsonType::String; }
        [[nodiscard]] bool IsArray() const { return GetType() == JsonType::Array; }
        [[nodiscard]] bool IsObject() const { return GetType() == JsonType::Object; }

        /// @brief bool の値（bool でなければ fallback）。
        [[nodiscard]] bool GetBool(bool fallback = false) const;

        /// @brief 数の値（数でなければ fallback）。
        [[nodiscard]] double GetNumber(double fallback = 0.0) const;

        /// @brief 整数の値（数でない、小数がある、int の範囲の外なら fallback）。
        [[nodiscard]] int GetInt(int fallback = 0) const;

        /// @brief 文字列の値（文字列でなければ fallback。この値が生きている間だけ有効）。
        [[nodiscard]] std::string_view GetString(std::string_view fallback = {}) const;

        /// @brief 配列かオブジェクトの要素の数（どちらでもなければ 0）。
        [[nodiscard]] std::size_t GetSize() const;

        // 配列の口

        /// @brief 配列の末尾に値を足す（配列でなければアサートして何もしない）。
        /// @return 自分（続けて足せるように）
        JsonValue& Add(JsonValue value);

        /// @brief 配列の index 番目（配列でないか、範囲の外なら nullptr）。
        [[nodiscard]] const JsonValue* At(std::size_t index) const;
        [[nodiscard]] JsonValue* At(std::size_t index);

        /// @brief 配列の中身（配列でなければ nullptr）。
        [[nodiscard]] const JsonArray* FindArray() const;

        // オブジェクトの口

        /// @brief 鍵の値を置く（あれば置き換え、無ければ末尾に足す。オブジェクトでなければアサートして何もしない）。
        /// @return 自分（続けて置けるように）
        JsonValue& Set(std::string_view key, JsonValue value);

        /// @brief 鍵の値（オブジェクトでないか、無ければ nullptr）。
        [[nodiscard]] const JsonValue* Find(std::string_view key) const;
        [[nodiscard]] JsonValue* Find(std::string_view key);

        /// @brief 鍵を消す（オブジェクトでないか、無ければ false）。
        bool Remove(std::string_view key);

        /// @brief オブジェクトの中身（オブジェクトでなければ nullptr）。
        [[nodiscard]] const JsonObject* FindObject() const;

        /// @brief 鍵の値を読む近道（オブジェクトでない、鍵が無い、型が違うときは fallback）。
        [[nodiscard]] bool GetMemberBool(std::string_view key, bool fallback = false) const;
        [[nodiscard]] double GetMemberNumber(std::string_view key, double fallback = 0.0) const;
        [[nodiscard]] int GetMemberInt(std::string_view key, int fallback = 0) const;
        [[nodiscard]] std::string_view GetMemberString(std::string_view key, std::string_view fallback = {}) const;

        /// @brief 同じ型で同じ中身か（数は == で比べる。オブジェクトは鍵の順も同じであること）。
        [[nodiscard]] bool operator==(const JsonValue& other) const;

    private:
        struct NumberTag {};
        struct BoolTag {};

        /// @brief 数の値（有限でなければアサートし、null にする）。
        JsonValue(double value, NumberTag);

        /// @brief bool の値。
        JsonValue(bool value, BoolTag);

        /// @brief 整数を double で正確に持てる大きさの上限（2^53）。
        static constexpr std::int64_t kMaxExactInteger = std::int64_t{ 1 } << 53;

        /// @brief 整数が double で正確に持てる大きさ（2^53 以下）だったかをアサートする。
        static void AssertIntegerIsExact(bool isExact);

        std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject> m_value; ///< index の順は JsonType と同じ
    };

    /// @brief オブジェクトの 1 項目。
    struct JsonMember {
        std::string m_key; ///< 鍵（UTF-8）
        JsonValue m_value;

        [[nodiscard]] bool operator==(const JsonMember& other) const = default;
    };

    /// @brief TryParseJson が失敗したときの場所と理由。
    struct JsonParseError {
        std::size_t m_line = 0;   ///< 1 始まり（LF で数える）
        std::size_t m_column = 0; ///< 1 始まり（UTF-8 のバイトで数える）
        std::string m_message;    ///< 理由（英語）
    };

    /// @brief JSON の文を読む（RFC 8259。注釈と末尾のコンマは許さない。頭の BOM は読み飛ばす。深さは kJsonMaxDepth まで）。
    /// @param text     UTF-8 の文（正しさは確かめない）
    /// @param outError 失敗したときの場所と理由（nullptr なら書かない）
    /// @return 読めなければ std::nullopt（ログは出さない。何の文かを知っている呼んだ側が出す）
    /// @note  数は double にする（範囲の外は誤り）。文字列の \u の対になっていないサロゲートは U+FFFD にする（WideToUtf8 と同じ扱い）。
    ///        重なった鍵は後の物で置き換え、場所は最初の物（鍵が多くても、鍵の数 × log で片付ける）。
    [[nodiscard]] std::optional<JsonValue> TryParseJson(std::string_view text, JsonParseError* outError = nullptr);

    /// @brief JsonParseError を "line 3, column 14: unexpected character ','" の形の文にする（ログ用）。
    [[nodiscard]] std::string DescribeJsonParseError(const JsonParseError& error);

    /// @brief 配列とオブジェクトの入れ子の深さの上限（これを超えると TryParseJson は誤りにする）。
    inline constexpr std::size_t kJsonMaxDepth = 64;

    /// @brief WriteJson の書き方。
    enum class JsonWriteStyle : std::uint8_t {
        Pretty,  ///< 2 文字の字下げと LF で読みやすく。終わりに LF を 1 つ付ける（ファイル用）
        Compact, ///< 空白なしの 1 行
    };

    /// @brief JSON の文を書く（UTF-8、BOM なし。数は最短の往復（整数の値は小数点なし）。鍵は入れた順）。
    [[nodiscard]] std::string WriteJson(const JsonValue& value, JsonWriteStyle style = JsonWriteStyle::Pretty);
} // namespace Engine
