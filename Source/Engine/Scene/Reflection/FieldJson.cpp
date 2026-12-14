#include "Engine/Scene/Reflection/FieldJson.h"

#include <format>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/FieldReferences.h"
#include "Engine/Scene/Reflection/TypeRegistry.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 種類 kind の値を、ファイルの形にする（列挙の名前、構造体と配列の中）。
        [[nodiscard]] JsonValue ToFileValue(const FieldInfo& field, FieldKind kind, const JsonValue& value) {
            switch (kind) {
            case FieldKind::Enum:
                if (value.IsNumber()) {
                    if (const FieldEnumItem* item = field.FindEnumItem(static_cast<std::int64_t>(value.GetNumber()))) {
                        return JsonValue(item->m_name);
                    }
                }
                return value;
            case FieldKind::Struct: {
                if (!value.IsObject() || field.m_struct == nullptr) {
                    return value;
                }
                JsonValue object = JsonValue::MakeObject();
                for (const FieldInfo& sub : field.m_struct->m_fields) {
                    if (!sub.m_isSaved) {
                        continue;
                    }
                    if (const JsonValue* member = value.Find(sub.m_name)) {
                        object.Set(sub.m_name, ToFileFieldValue(sub, *member));
                    }
                }
                return object;
            }
            case FieldKind::Optional:
                return value.IsNull() ? value : ToFileValue(field, field.m_elementKind, value);
            case FieldKind::Array: {
                if (!value.IsArray()) {
                    return value;
                }
                JsonValue array = JsonValue::MakeArray();
                for (std::size_t i = 0; i < value.GetSize(); ++i) {
                    array.Add(ToFileValue(field, field.m_elementKind, *value.At(i)));
                }
                return array;
            }
            default:
                return value;
            }
        }

        /// @brief 種類 kind のファイルの形を、値の JSON にする。
        [[nodiscard]] JsonValue FromFileValue(const FieldInfo& field, FieldKind kind, const JsonValue& value) {
            switch (kind) {
            case FieldKind::Enum:
                if (value.IsString()) {
                    if (const FieldEnumItem* item = field.FindEnumItem(value.GetString())) {
                        return JsonValue(item->m_value);
                    }
                }
                return value;
            case FieldKind::Struct: {
                if (!value.IsObject() || field.m_struct == nullptr) {
                    return value;
                }
                JsonValue object = JsonValue::MakeObject();
                for (const FieldInfo& sub : field.m_struct->m_fields) {
                    const JsonValue* member = value.Find(sub.m_name);
                    for (std::size_t i = 0; member == nullptr && i < sub.m_formerNames.size(); ++i) {
                        member = value.Find(sub.m_formerNames[i]);
                    }
                    if (member != nullptr && sub.m_isSaved) {
                        object.Set(sub.m_name, FromFileFieldValue(sub, *member));
                    }
                }
                return object;
            }
            case FieldKind::Optional:
                return value.IsNull() ? value : FromFileValue(field, field.m_elementKind, value);
            case FieldKind::Array: {
                if (!value.IsArray()) {
                    return value;
                }
                JsonValue array = JsonValue::MakeArray();
                for (std::size_t i = 0; i < value.GetSize(); ++i) {
                    array.Add(FromFileValue(field, field.m_elementKind, *value.At(i)));
                }
                return array;
            }
            default:
                return value;
            }
        }

        /// @brief Warn をログに出し、結果にも残す。
        void AddWarning(FieldReadReport& report, std::string message) {
            ENGINE_LOG_WARN(message);
            report.m_warnings.push_back(std::move(message));
        }
    } // namespace

    JsonValue ToFileFieldValue(const FieldInfo& field, const JsonValue& value) { return ToFileValue(field, field.m_kind, value); }

    JsonValue FromFileFieldValue(const FieldInfo& field, const JsonValue& value) { return FromFileValue(field, field.m_kind, value); }

    JsonValue WriteFieldsToJson(const FieldList& fields, const void* object, IFieldReferenceResolver* resolver) {
        JsonValue json = JsonValue::MakeObject();
        for (const FieldInfo& field : fields.m_fields) {
            if (field.m_isSaved) {
                if (resolver != nullptr) {
                    resolver->SetCurrentField(field.m_name);
                }
                json.Set(field.m_name, ToFileFieldValue(field, field.GetValue(object, resolver)));
            }
        }
        return json;
    }

    FieldReadReport ReadFieldsFromJson(const FieldList& fields, void* object, const JsonValue& json, std::string_view context, IFieldReferenceResolver* resolver) {
        FieldReadReport report;
        if (!json.IsObject()) {
            AddWarning(report, std::format("{}: the fields are not a JSON object.", context));
            return report;
        }
        // 表の並びの順に入れる（セッターの順の縛りを並びで守る。E1 の問 7 の A）
        for (const FieldInfo& field : fields.m_fields) {
            const JsonValue* member = json.Find(field.m_name);
            for (std::size_t i = 0; member == nullptr && i < field.m_formerNames.size(); ++i) {
                member = json.Find(field.m_formerNames[i]);
            }
            if (member == nullptr || !field.m_isSaved) {
                continue;
            }
            std::string error;
            if (field.TrySetValue(object, FromFileFieldValue(field, *member), &error, resolver)) {
                ++report.m_readCount;
            }
            else {
                AddWarning(report, std::format("{}: skipped the field '{}' ({}).", context, field.m_name, error));
            }
        }
        // 表に無い欄（前の版の欄、書き損じ）は飛ばす
        if (const JsonObject* members = json.FindObject()) {
            for (const JsonMember& member : *members) {
                if (fields.Find(member.m_key) == nullptr) {
                    AddWarning(report, std::format("{}: skipped the unknown field '{}'.", context, member.m_key));
                }
            }
        }
        return report;
    }

    JsonValue WriteComponentFields(const Component& component, IFieldReferenceResolver* resolver) {
        const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component.GetTypeId());
        if (registration == nullptr || registration->m_fields == nullptr) {
            return JsonValue::MakeObject();
        }
        return WriteFieldsToJson(*registration->m_fields, registration->m_toConstObject(component), resolver);
    }

    FieldReadReport ReadComponentFields(Component& component, const JsonValue& json, IFieldReferenceResolver* resolver) {
        const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component.GetTypeId());
        if (registration == nullptr || registration->m_fields == nullptr) {
            FieldReadReport report;
            AddWarning(report, std::format("{}: the component type is not registered (ENGINE_REGISTER_COMPONENT), so it has no field table.", component.GetTypeId().GetName()));
            return report;
        }
        return ReadFieldsFromJson(*registration->m_fields, registration->m_toObject(component), json, component.GetTypeId().GetName(), resolver);
    }
} // namespace Engine
