#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Scene/Reflection/FieldInfo.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    class Component;

    /// @brief ReadFieldsFromJson の結果。
    struct FieldReadReport final {
        std::size_t m_readCount = 0;          ///< 入れた欄の数
        std::vector<std::string> m_warnings;  ///< 入れなかった物の文（英語。同じ文を Warn でログにも出す）
    };

    /// @brief 欄の表を回して、ファイルに書く形の JSON（オブジェクト）にする（エンジン化の E1 ⑤）。
    /// @note  保存しない欄（NotSaved、ReadOnly）は書かない。列挙はファイルに名前の文字で書く（項目に無い値は数のまま）。並びは表の並び。
    /// @param resolver 資産と物の参照の口（エンジン化の E2 ②。無ければ、資産と物の欄は null と書く）
    [[nodiscard]] JsonValue WriteFieldsToJson(const FieldList& fields, const void* object, IFieldReferenceResolver* resolver = nullptr);

    /// @brief ファイルの JSON（オブジェクト）を、表の並びの順に入れる（エンジン化の E1 ⑤）。
    /// @param context ログの文に付ける名前（型の名前など）
    /// @note  知らない欄、型の違い、範囲の外は Warn にして飛ばす（ほかの欄は入れる）。無い欄は今の値のまま。前の名前（FormerName）も受ける。
    ///        列挙は名前の文字と数の両方を受ける。保存しない欄（NotSaved、ReadOnly）はファイルにあっても入れない。
    /// @param resolver 資産と物の参照の口（エンジン化の E2 ②。無ければ、資産と物の欄は null だけを入れられる）
    FieldReadReport ReadFieldsFromJson(const FieldList& fields, void* object, const JsonValue& json, std::string_view context, IFieldReferenceResolver* resolver = nullptr);

    /// @brief 値の JSON（列挙は数）を、ファイルの形（列挙は名前）にする。構造体と配列の中も直す。
    [[nodiscard]] JsonValue ToFileFieldValue(const FieldInfo& field, const JsonValue& value);

    /// @brief ファイルの形（列挙は名前）を、値の JSON（列挙は数）にする。知らない名前は、そのまま返す（入れるときに型の違いになる）。
    [[nodiscard]] JsonValue FromFileFieldValue(const FieldInfo& field, const JsonValue& value);

    /// @brief 登録した Component の欄を、ファイルの形の JSON にする（表の無い型は空のオブジェクト）。
    [[nodiscard]] JsonValue WriteComponentFields(const Component& component, IFieldReferenceResolver* resolver = nullptr);

    /// @brief ファイルの形の JSON を、登録した Component の欄に入れる（表の無い型は何もせず、Warn を 1 つ出す）。
    FieldReadReport ReadComponentFields(Component& component, const JsonValue& json, IFieldReferenceResolver* resolver = nullptr);
} // namespace Engine
