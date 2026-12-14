#include "Engine/Scene/Reflection/FieldInfo.h"

#include <cmath>
#include <format>
#include <string>

namespace Engine {
    namespace {
        /// @brief 数が範囲の中か（範囲が無ければ true）。float で持つ欄（Float、Vector2〜4）は float の精度で比べる
        ///        （Angle の度からラジアンへの変換は倍精度なので、float に丸めた値が範囲の端の倍精度の値より少し外れることがあるため）。
        /// @param kind 値の種類（Optional と Array の中身を見るときは中身の種類）
        [[nodiscard]] bool IsInRange(const FieldInfo& field, FieldKind kind, double value) {
            if (!field.m_hasRange) {
                return true;
            }
            // 端を含むか含まないかは、欄の印（MinExclusive、MaxExclusive）で決める。無い端は ±無限大
            const auto isInside = [&field](auto v, auto min, auto max) {
                const bool isAboveMin = field.m_isMinExclusive ? v > min : v >= min;
                const bool isBelowMax = field.m_isMaxExclusive ? v < max : v <= max;
                return isAboveMin && isBelowMax;
            };
            switch (kind) {
            case FieldKind::Float:
            case FieldKind::Vector2:
            case FieldKind::Vector3:
            case FieldKind::Vector4:
                return isInside(static_cast<float>(value), static_cast<float>(field.m_min), static_cast<float>(field.m_max));
            default:
                return isInside(value, field.m_min, field.m_max);
            }
        }

        /// @brief 範囲の文字（"[0, 1]"、"(0, inf]" の形。断った訳に使う）。
        [[nodiscard]] std::string FormatRange(const FieldInfo& field) {
            return std::format("{}{}, {}{}", field.m_isMinExclusive ? '(' : '[', field.m_min, field.m_max, field.m_isMaxExclusive ? ')' : ']');
        }

        /// @brief 値の JSON が、欄の範囲と項目に合うか（型は見ない。型は m_set が見る）。
        /// @param kind 値の種類（Optional と Array の中身を見るときは中身の種類。中身が Optional と Array になることは無い。FieldValue.h の static_assert）
        [[nodiscard]] bool IsAllowedValue(const FieldInfo& field, FieldKind kind, const JsonValue& value, std::string* outError) {
            switch (kind) {
            case FieldKind::Int:
            case FieldKind::UInt:
            case FieldKind::Float:
            case FieldKind::Enum:
                if (value.IsNumber()) {
                    if (!IsInRange(field, kind, value.GetNumber())) {
                        if (outError != nullptr) {
                            *outError = std::format("{} is out of range {}", value.GetNumber(), FormatRange(field));
                        }
                        return false;
                    }
                    if (!field.m_enumItems.empty() && field.FindEnumItem(static_cast<std::int64_t>(value.GetNumber())) == nullptr) {
                        if (outError != nullptr) {
                            *outError = std::format("{} is not one of the choices", value.GetNumber());
                        }
                        return false;
                    }
                }
                return true;
            case FieldKind::Vector2:
            case FieldKind::Vector3:
            case FieldKind::Vector4:
                if (field.m_hasRange && value.IsArray()) {
                    for (std::size_t i = 0; i < value.GetSize(); ++i) {
                        const JsonValue* element = value.At(i);
                        if (element->IsNumber() && !IsInRange(field, kind, element->GetNumber())) {
                            if (outError != nullptr) {
                                *outError = std::format("element {} ({}) is out of range {}", i, element->GetNumber(), FormatRange(field));
                            }
                            return false;
                        }
                    }
                }
                return true;
            case FieldKind::Optional:
                // 無し（null）はいつも受ける。有りは中身の種類で見る
                return value.IsNull() || IsAllowedValue(field, field.m_elementKind, value, outError);
            case FieldKind::Array:
                if (value.IsArray()) {
                    for (std::size_t i = 0; i < value.GetSize(); ++i) {
                        if (!IsAllowedValue(field, field.m_elementKind, *value.At(i), outError)) {
                            if (outError != nullptr) {
                                *outError = std::format("element {}: {}", i, *outError);
                            }
                            return false;
                        }
                    }
                }
                return true;
            default:
                return true;
            }
        }
    } // namespace

    JsonValue FieldInfo::GetValue(const void* object, IFieldReferenceResolver* resolver) const { return m_get ? m_get(object, resolver) : JsonValue(nullptr); }

    bool FieldInfo::TrySetValue(void* object, const JsonValue& value, std::string* outError, IFieldReferenceResolver* resolver) const {
        if (m_isReadOnly || !m_set) {
            if (outError != nullptr) {
                *outError = "the field is read-only";
            }
            return false;
        }
        if (!IsAllowedValue(*this, m_kind, value, outError)) {
            return false;
        }
        if (!m_set(object, value, resolver)) {
            if (outError != nullptr) {
                *outError = "the value does not match the field type";
            }
            return false;
        }
        if (m_onChanged) {
            m_onChanged(object);
        }
        return true;
    }

    bool FieldInfo::IsVisible(const void* object) const { return !m_isVisible || m_isVisible(object); }

    bool FieldInfo::HasName(std::string_view name) const {
        if (m_name == name) {
            return true;
        }
        for (const std::string& former : m_formerNames) {
            if (former == name) {
                return true;
            }
        }
        return false;
    }

    const FieldEnumItem* FieldInfo::FindEnumItem(std::int64_t value) const {
        for (const FieldEnumItem& item : m_enumItems) {
            if (item.m_value == value) {
                return &item;
            }
        }
        return nullptr;
    }

    const FieldEnumItem* FieldInfo::FindEnumItem(std::string_view name) const {
        for (const FieldEnumItem& item : m_enumItems) {
            if (item.m_name == name) {
                return &item;
            }
        }
        return nullptr;
    }

    const FieldInfo* FieldList::Find(std::string_view name) const {
        for (const FieldInfo& field : m_fields) {
            if (field.HasName(name)) {
                return &field;
            }
        }
        return nullptr;
    }
} // namespace Engine
