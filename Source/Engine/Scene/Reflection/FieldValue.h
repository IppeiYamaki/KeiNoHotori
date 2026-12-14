#pragma once

#include <cmath>
#include <concepts>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeinfo>
#include <vector>

#include "Engine/Scene/Reflection/FieldInfo.h"
#include "Engine/Scene/Reflection/FieldReferences.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Json.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    /// @brief 自分の欄の表を持つ構造体（public の static void Describe(StructBuilder<S>&) がある）。
    template <class S>
    concept DescribedStruct = std::is_class_v<S> && requires(TypeBuilder<S>& builder) { S::Describe(builder); };

    /// @brief 構造体 S の欄の表を作る（S::Describe を呼ぶ）。TypeBuilder.h で定義する。
    template <DescribedStruct S>
    [[nodiscard]] std::shared_ptr<const FieldList> MakeFieldList();

    namespace Detail {
        [[nodiscard]] inline bool IsFiniteNumber(const JsonValue& value) { return value.IsNumber() && std::isfinite(value.GetNumber()); }

        /// @brief 長さ count の、有限の数の配列か。
        [[nodiscard]] inline bool IsNumberArray(const JsonValue& value, std::size_t count) {
            if (!value.IsArray() || value.GetSize() != count) {
                return false;
            }
            for (std::size_t i = 0; i < count; ++i) {
                if (!IsFiniteNumber(*value.At(i))) {
                    return false;
                }
            }
            return true;
        }

        /// @brief 数の配列にする（有限でない数が 1 つでもあれば null。float の欄と同じく、JSON に書けない数を書かない）。
        [[nodiscard]] inline JsonValue MakeNumberArray(std::initializer_list<float> values) {
            JsonValue array = JsonValue::MakeArray();
            for (float v : values) {
                if (!std::isfinite(v)) {
                    return JsonValue(nullptr);
                }
                array.Add(v);
            }
            return array;
        }

        /// @brief std::optional か std::vector か（欄の Optional と Array は入れ子にしない。インスペクターと検査が、中身の種類を 1 段だけ持つため）。
        template <class V>
        inline constexpr bool kIsOptionalOrVector = false;
        template <class V>
        inline constexpr bool kIsOptionalOrVector<std::optional<V>> = true;
        template <class V, class Allocator>
        inline constexpr bool kIsOptionalOrVector<std::vector<V, Allocator>> = true;
    } // namespace Detail

    /// @brief 欄の値の型ごとの、種類と値の JSON との行き来（エンジン化の E1 ②）。対応する型だけ特殊化する。
    /// @note  ToJson / FromJson の sub は、構造体（と、中身が構造体の Optional・Array）の欄の表。ほかの型では使わない。
    ///        resolver は資産と物の参照の口（エンジン化の E2 ②。構造体・Optional・Array は中身へ渡す。資産と物の型だけが使う）。
    template <class V>
    struct FieldValueTraits;

    template <>
    struct FieldValueTraits<bool> {
        static constexpr FieldKind kKind = FieldKind::Bool;
        static JsonValue ToJson(bool value, const FieldList*, IFieldReferenceResolver* = nullptr) { return JsonValue(value); }
        static bool FromJson(const JsonValue& json, bool& out, const FieldList*, IFieldReferenceResolver* = nullptr) {
            if (!json.IsBool()) {
                return false;
            }
            out = json.GetBool();
            return true;
        }
    };

    template <std::integral V>
        requires(!std::same_as<V, bool> && !std::same_as<V, char> && !std::same_as<V, wchar_t> && !std::same_as<V, char8_t> && !std::same_as<V, char16_t> &&
                 !std::same_as<V, char32_t> && sizeof(V) <= 4)
    struct FieldValueTraits<V> {
        static constexpr FieldKind kKind = std::is_signed_v<V> ? FieldKind::Int : FieldKind::UInt;
        static JsonValue ToJson(V value, const FieldList*, IFieldReferenceResolver* = nullptr) { return JsonValue(value); }
        static bool FromJson(const JsonValue& json, V& out, const FieldList*, IFieldReferenceResolver* = nullptr) {
            if (!Detail::IsFiniteNumber(json)) {
                return false;
            }
            const double number = json.GetNumber();
            if (number != std::floor(number) || number < static_cast<double>(std::numeric_limits<V>::lowest()) || number > static_cast<double>(std::numeric_limits<V>::max())) {
                return false;
            }
            out = static_cast<V>(number);
            return true;
        }
    };

    template <>
    struct FieldValueTraits<float> {
        static constexpr FieldKind kKind = FieldKind::Float;
        static JsonValue ToJson(float value, const FieldList*, IFieldReferenceResolver* = nullptr) { return std::isfinite(value) ? JsonValue(value) : JsonValue(nullptr); }
        static bool FromJson(const JsonValue& json, float& out, const FieldList*, IFieldReferenceResolver* = nullptr) {
            if (!Detail::IsFiniteNumber(json)) {
                return false;
            }
            out = static_cast<float>(json.GetNumber());
            return std::isfinite(out);
        }
    };

    template <>
    struct FieldValueTraits<Vector2> {
        static constexpr FieldKind kKind = FieldKind::Vector2;
        static JsonValue ToJson(const Vector2& v, const FieldList*, IFieldReferenceResolver* = nullptr) { return Detail::MakeNumberArray({ v.x, v.y }); }
        static bool FromJson(const JsonValue& json, Vector2& out, const FieldList*, IFieldReferenceResolver* = nullptr) {
            if (!Detail::IsNumberArray(json, 2)) {
                return false;
            }
            out = Vector2(static_cast<float>(json.At(0)->GetNumber()), static_cast<float>(json.At(1)->GetNumber()));
            return true;
        }
    };

    template <>
    struct FieldValueTraits<Vector3> {
        static constexpr FieldKind kKind = FieldKind::Vector3;
        static JsonValue ToJson(const Vector3& v, const FieldList*, IFieldReferenceResolver* = nullptr) { return Detail::MakeNumberArray({ v.x, v.y, v.z }); }
        static bool FromJson(const JsonValue& json, Vector3& out, const FieldList*, IFieldReferenceResolver* = nullptr) {
            if (!Detail::IsNumberArray(json, 3)) {
                return false;
            }
            out = Vector3(static_cast<float>(json.At(0)->GetNumber()), static_cast<float>(json.At(1)->GetNumber()), static_cast<float>(json.At(2)->GetNumber()));
            return true;
        }
    };

    template <>
    struct FieldValueTraits<Vector4> {
        static constexpr FieldKind kKind = FieldKind::Vector4;
        static JsonValue ToJson(const Vector4& v, const FieldList*, IFieldReferenceResolver* = nullptr) { return Detail::MakeNumberArray({ v.x, v.y, v.z, v.w }); }
        static bool FromJson(const JsonValue& json, Vector4& out, const FieldList*, IFieldReferenceResolver* = nullptr) {
            if (!Detail::IsNumberArray(json, 4)) {
                return false;
            }
            out = Vector4(static_cast<float>(json.At(0)->GetNumber()), static_cast<float>(json.At(1)->GetNumber()), static_cast<float>(json.At(2)->GetNumber()),
                static_cast<float>(json.At(3)->GetNumber()));
            return true;
        }
    };

    template <>
    struct FieldValueTraits<Quaternion> {
        static constexpr FieldKind kKind = FieldKind::Quaternion;
        static JsonValue ToJson(const Quaternion& q, const FieldList*, IFieldReferenceResolver* = nullptr) { return Detail::MakeNumberArray({ q.x, q.y, q.z, q.w }); }
        static bool FromJson(const JsonValue& json, Quaternion& out, const FieldList*, IFieldReferenceResolver* = nullptr) {
            if (!Detail::IsNumberArray(json, 4)) {
                return false;
            }
            Quaternion q;
            q.x = static_cast<float>(json.At(0)->GetNumber());
            q.y = static_cast<float>(json.At(1)->GetNumber());
            q.z = static_cast<float>(json.At(2)->GetNumber());
            q.w = static_cast<float>(json.At(3)->GetNumber());
            out = q;
            return true;
        }
    };

    template <>
    struct FieldValueTraits<std::string> {
        static constexpr FieldKind kKind = FieldKind::String;
        static JsonValue ToJson(const std::string& value, const FieldList*, IFieldReferenceResolver* = nullptr) { return JsonValue(value); }
        static bool FromJson(const JsonValue& json, std::string& out, const FieldList*, IFieldReferenceResolver* = nullptr) {
            if (!json.IsString()) {
                return false;
            }
            out = std::string(json.GetString());
            return true;
        }
    };

    template <>
    struct FieldValueTraits<std::wstring> {
        static constexpr FieldKind kKind = FieldKind::WString;
        static JsonValue ToJson(const std::wstring& value, const FieldList*, IFieldReferenceResolver* = nullptr) { return JsonValue(WideToUtf8(value)); }
        static bool FromJson(const JsonValue& json, std::wstring& out, const FieldList*, IFieldReferenceResolver* = nullptr) {
            if (!json.IsString()) {
                return false;
            }
            // UTF-8 からワイドへの変換は、パスの変換の口を使う（正しくない UTF-8 は断る）
            const std::optional<std::filesystem::path> converted = TryUtf8ToPath(json.GetString());
            if (!converted.has_value()) {
                return false;
            }
            out = converted->native();
            return true;
        }
    };

    template <class E>
        requires std::is_enum_v<E>
    struct FieldValueTraits<E> {
        static constexpr FieldKind kKind = FieldKind::Enum;
        using Underlying = std::underlying_type_t<E>;
        static JsonValue ToJson(E value, const FieldList*, IFieldReferenceResolver* = nullptr) { return JsonValue(static_cast<std::int64_t>(static_cast<Underlying>(value))); }
        static bool FromJson(const JsonValue& json, E& out, const FieldList*, IFieldReferenceResolver* = nullptr) {
            Underlying underlying{};
            if (!FieldValueTraits<Underlying>::FromJson(json, underlying, nullptr)) {
                return false;
            }
            out = static_cast<E>(underlying);
            return true;
        }
    };

    template <DescribedStruct S>
    struct FieldValueTraits<S> {
        static constexpr FieldKind kKind = FieldKind::Struct;
        static JsonValue ToJson(const S& value, const FieldList* sub, IFieldReferenceResolver* resolver = nullptr) {
            JsonValue object = JsonValue::MakeObject();
            if (sub != nullptr) {
                for (const FieldInfo& field : sub->m_fields) {
                    object.Set(field.m_name, field.GetValue(&value, resolver));
                }
            }
            return object;
        }
        static bool FromJson(const JsonValue& json, S& out, const FieldList* sub, IFieldReferenceResolver* resolver = nullptr) {
            if (!json.IsObject() || sub == nullptr) {
                return false;
            }
            // 表の並びの順に入れる。無い欄は今の値のまま。1 つでも入らなければ false（構造体は値ごと入れ替えるので、途中の物は捨てる）
            S value = out;
            for (const FieldInfo& field : sub->m_fields) {
                const JsonValue* member = json.Find(field.m_name);
                for (std::size_t i = 0; member == nullptr && i < field.m_formerNames.size(); ++i) {
                    member = json.Find(field.m_formerNames[i]);
                }
                if (member == nullptr || field.m_isReadOnly) {
                    continue;
                }
                if (!field.TrySetValue(&value, *member, nullptr, resolver)) {
                    return false;
                }
            }
            out = std::move(value);
            return true;
        }
    };

    template <class V>
    struct FieldValueTraits<std::optional<V>> {
        static_assert(!Detail::kIsOptionalOrVector<V>, "std::optional of std::optional or std::vector is not supported by the field table (engine E1). Wrap the inner value in a described struct.");
        static constexpr FieldKind kKind = FieldKind::Optional;
        static constexpr FieldKind kElementKind = FieldValueTraits<V>::kKind;
        static JsonValue ToJson(const std::optional<V>& value, const FieldList* sub, IFieldReferenceResolver* resolver = nullptr) { return value.has_value() ? FieldValueTraits<V>::ToJson(*value, sub, resolver) : JsonValue(nullptr); }
        static bool FromJson(const JsonValue& json, std::optional<V>& out, const FieldList* sub, IFieldReferenceResolver* resolver = nullptr) {
            if (json.IsNull()) {
                out.reset();
                return true;
            }
            V value = out.has_value() ? *out : V{};
            if (!FieldValueTraits<V>::FromJson(json, value, sub, resolver)) {
                return false;
            }
            out = std::move(value);
            return true;
        }
    };

    template <class V>
    struct FieldValueTraits<std::vector<V>> {
        static_assert(!Detail::kIsOptionalOrVector<V>, "std::vector of std::optional or std::vector is not supported by the field table (engine E1). Wrap the inner value in a described struct.");
        static constexpr FieldKind kKind = FieldKind::Array;
        static constexpr FieldKind kElementKind = FieldValueTraits<V>::kKind;
        static JsonValue ToJson(const std::vector<V>& values, const FieldList* sub, IFieldReferenceResolver* resolver = nullptr) {
            JsonValue array = JsonValue::MakeArray();
            for (const V& value : values) {
                array.Add(FieldValueTraits<V>::ToJson(value, sub, resolver));
            }
            return array;
        }
        static bool FromJson(const JsonValue& json, std::vector<V>& out, const FieldList* sub, IFieldReferenceResolver* resolver = nullptr) {
            if (!json.IsArray()) {
                return false;
            }
            std::vector<V> values;
            values.reserve(json.GetSize());
            for (std::size_t i = 0; i < json.GetSize(); ++i) {
                V value{};
                if (!FieldValueTraits<V>::FromJson(*json.At(i), value, sub, resolver)) {
                    return false;
                }
                values.push_back(std::move(value));
            }
            out = std::move(values);
            return true;
        }
    };

    /// @brief 資産の std::shared_ptr（T は AssetKindOf のある型。const も可。エンジン化の E2 ②）。値の JSON は参照の口が作る参照（無しは null）。
    /// @note  口が無いと、書くと null、読むと失敗（null だけは入れられる）。引けない資産（コードで作った物）は、口が null にする。
    template <FieldAsset T>
    struct FieldValueTraits<std::shared_ptr<T>> {
        static constexpr FieldKind kKind = FieldKind::Asset;
        static constexpr AssetKind kAssetKind = AssetKindOf<std::remove_const_t<T>>::kKind;
        static JsonValue ToJson(const std::shared_ptr<T>& value, const FieldList*, IFieldReferenceResolver* resolver = nullptr) {
            if (value == nullptr || resolver == nullptr) {
                return JsonValue(nullptr);
            }
            return resolver->WriteAssetReference(kAssetKind, value);
        }
        static bool FromJson(const JsonValue& json, std::shared_ptr<T>& out, const FieldList*, IFieldReferenceResolver* resolver = nullptr) {
            if (json.IsNull()) {
                out = nullptr;
                return true;
            }
            if (resolver == nullptr) {
                return false;
            }
            const std::shared_ptr<const void> asset = resolver->ReadAssetReference(kAssetKind, json);
            if (asset == nullptr) {
                return false;
            }
            // 口は kAssetKind の型の物を返す（AssetManager の物は const でない物もあるので、const を外して戻す）
            out = std::const_pointer_cast<std::remove_const_t<T>>(std::static_pointer_cast<const std::remove_const_t<T>>(asset));
            return true;
        }
    };

    /// @brief 物の Handle（エンジン化の E2 ②）。値の JSON は物の ID の文字（無しは null）。
    template <>
    struct FieldValueTraits<GameObjectHandle> {
        static constexpr FieldKind kKind = FieldKind::Object;
        static JsonValue ToJson(const GameObjectHandle& value, const FieldList*, IFieldReferenceResolver* resolver = nullptr) {
            if (value == GameObjectHandle() || resolver == nullptr) {
                return JsonValue(nullptr);
            }
            return resolver->WriteObjectReference(value);
        }
        static bool FromJson(const JsonValue& json, GameObjectHandle& out, const FieldList*, IFieldReferenceResolver* resolver = nullptr) {
            if (json.IsNull()) {
                out = GameObjectHandle();
                return true;
            }
            if (resolver == nullptr) {
                return false;
            }
            const std::optional<GameObjectHandle> handle = resolver->ReadObjectReference(json);
            if (!handle) {
                return false;
            }
            out = *handle;
            return true;
        }
    };

    /// @brief V が欄に使える型か。
    template <class V>
    concept FieldValue = requires { FieldValueTraits<V>::kKind; };

    namespace Detail {
        /// @brief V（と、Optional・Array の中身）が構造体なら、その欄の表を作る。構造体でなければ nullptr。
        template <class V>
        [[nodiscard]] std::shared_ptr<const FieldList> MakeSubFieldList() {
            if constexpr (DescribedStruct<V>) {
                return MakeFieldList<V>();
            }
            else {
                return nullptr;
            }
        }
        /// @brief 欄の値の型 V の、種類・中身の種類・構造体の表・整数の範囲を field に入れる。
        template <FieldValue V>
        void FillFieldKind(FieldInfo& field) {
            using Traits = FieldValueTraits<V>;
            field.m_kind = Traits::kKind;
            if constexpr (requires { Traits::kElementKind; }) {
                field.m_elementKind = Traits::kElementKind;
            }
            // 資産の種類（V か、Optional・Array の中身が資産の型のとき）
            if constexpr (requires { Traits::kAssetKind; }) {
                field.m_assetKind = Traits::kAssetKind;
            }
            else if constexpr (requires { FieldValueTraits<typename V::value_type>::kAssetKind; }) {
                if constexpr (Detail::kIsOptionalOrVector<V>) {
                    field.m_assetKind = FieldValueTraits<typename V::value_type>::kAssetKind;
                }
            }
            if constexpr (std::integral<V> && !std::same_as<V, bool>) {
                field.m_integerMin = static_cast<std::int64_t>(std::numeric_limits<V>::lowest());
                field.m_integerMax = static_cast<std::uint64_t>(std::numeric_limits<V>::max());
            }
            if constexpr (std::is_enum_v<V>) {
                // MSVC の type_info::name() は "enum Engine::LightType" の形。頭の "enum " を外す（コードとしてコピーの "<型>::<項目>" に使う）
                std::string_view name = typeid(V).name();
                constexpr std::string_view kEnumKeyword = "enum ";
                if (name.starts_with(kEnumKeyword)) {
                    name.remove_prefix(kEnumKeyword.size());
                }
                field.m_typeName = std::string(name);
            }
        }

        /// @brief 欄の値の型 V の、構造体の表（中身が構造体の Optional と Array も）。
        template <class V>
        struct SubFieldListOf {
            static std::shared_ptr<const FieldList> Make() { return MakeSubFieldList<V>(); }
        };
        template <class V>
        struct SubFieldListOf<std::optional<V>> {
            static std::shared_ptr<const FieldList> Make() { return MakeSubFieldList<V>(); }
        };
        template <class V>
        struct SubFieldListOf<std::vector<V>> {
            static std::shared_ptr<const FieldList> Make() { return MakeSubFieldList<V>(); }
        };
    } // namespace Detail
} // namespace Engine
