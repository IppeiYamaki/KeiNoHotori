#include "Engine/DebugTools/EditorObjectState.h"

#if ENGINE_DEBUG_TOOLS

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>
#include <utility>

#include "Engine/DebugTools/EditorCommands.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/Reflection/FieldInfo.h"
#include "Engine/Scene/Reflection/FieldReferences.h"
#include "Engine/Scene/Reflection/TypeRegistry.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    namespace {
        constexpr std::string_view kAssetPrefix = "#u"; ///< 写しの資産の参照の頭

        /// @brief 写しの欄の参照の口（資産は写しの表の番号、物は ID）。
        class StateReferences final : public IFieldReferenceResolver {
        public:
            StateReferences(const Scene& scene, std::vector<std::shared_ptr<const void>>& assets) : m_scene(&scene), m_assets(&assets) {}

            [[nodiscard]] JsonValue WriteAssetReference([[maybe_unused]] AssetKind kind, const std::shared_ptr<const void>& asset) override {
                if (asset == nullptr) {
                    return JsonValue(nullptr);
                }
                for (std::size_t i = 0; i < m_assets->size(); ++i) {
                    if ((*m_assets)[i] == asset) {
                        return JsonValue(std::format("{}{}", kAssetPrefix, i));
                    }
                }
                m_assets->push_back(asset);
                return JsonValue(std::format("{}{}", kAssetPrefix, m_assets->size() - 1));
            }

            [[nodiscard]] std::shared_ptr<const void> ReadAssetReference([[maybe_unused]] AssetKind kind, const JsonValue& reference) override {
                if (!reference.IsString() || !reference.GetString().starts_with(kAssetPrefix)) {
                    return nullptr;
                }
                const std::string_view digits = reference.GetString().substr(kAssetPrefix.size());
                std::size_t index = 0;
                const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), index);
                return error == std::errc() && end == digits.data() + digits.size() && index < m_assets->size() ? (*m_assets)[index] : nullptr;
            }

            [[nodiscard]] JsonValue WriteObjectReference(GameObjectHandle handle) override {
                const GameObject* object = m_scene->Resolve(handle);
                return object != nullptr ? JsonValue(FormatObjectId(object->GetId())) : JsonValue(nullptr);
            }

            [[nodiscard]] std::optional<GameObjectHandle> ReadObjectReference(const JsonValue& reference) override {
                const std::optional<ObjectId> id = reference.IsString() ? ParseObjectId(reference.GetString()) : std::nullopt;
                if (!id) {
                    return std::nullopt;
                }
                const GameObject* object = m_scene->FindById(*id);
                return object != nullptr ? object->GetHandle() : GameObjectHandle();
            }

        private:
            const Scene* m_scene = nullptr;
            std::vector<std::shared_ptr<const void>>* m_assets = nullptr;
        };

        [[nodiscard]] JsonValue ToJson(const Vector3& value) {
            JsonValue array = JsonValue::MakeArray();
            array.Add(JsonValue(value.x));
            array.Add(JsonValue(value.y));
            array.Add(JsonValue(value.z));
            return array;
        }

        [[nodiscard]] float ReadNumber(const JsonValue* array, std::size_t index, float fallback) {
            const JsonValue* value = array != nullptr && array->IsArray() ? array->At(index) : nullptr;
            return value != nullptr && value->IsNumber() ? static_cast<float>(value->GetNumber()) : fallback;
        }

        /// @brief object の、型の名前が type の index 番目の Component（取り除く予約の物は数えない）。
        [[nodiscard]] Component* FindSameTypeComponent(GameObject& object, std::string_view type, std::size_t index) {
            for (Component* component : object.GetComponents()) {
                if (component->IsPendingDestroy() || type != component->GetTypeId().GetName()) {
                    continue;
                }
                if (index == 0) {
                    return component;
                }
                --index;
            }
            return nullptr;
        }
    } // namespace

    EditorComponentState CaptureComponentState(const Component& component) {
        EditorComponentState state;
        state.m_type = component.GetTypeId().GetName();
        state.m_isEnabled = component.IsEnabled();
        state.m_assets = std::make_shared<std::vector<std::shared_ptr<const void>>>();
        state.m_fields = JsonValue::MakeObject();
        StateReferences references(component.GetScene(), *state.m_assets);
        if (const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component.GetTypeId()); registration != nullptr && registration->m_fields != nullptr) {
            const void* target = registration->m_toConstObject(component);
            for (const FieldInfo& field : registration->m_fields->m_fields) {
                if (field.m_isSaved && !field.m_isReadOnly) {
                    state.m_fields.Set(field.m_name, field.GetValue(target, &references));
                }
            }
        }
        return state;
    }

    void ApplyComponentState(Scene& scene, Component& component, const EditorComponentState& state) {
        if (component.IsEnabled() != state.m_isEnabled) {
            component.SetEnabled(state.m_isEnabled);
        }
        const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component.GetTypeId());
        if (registration == nullptr || registration->m_fields == nullptr) {
            return;
        }
        StateReferences references(scene, *state.m_assets);
        void* target = registration->m_toObject(component);
        for (const FieldInfo& field : registration->m_fields->m_fields) {
            const JsonValue* value = field.m_isSaved && !field.m_isReadOnly ? state.m_fields.Find(field.m_name) : nullptr;
            if (value == nullptr) {
                continue;
            }
            std::string error;
            if (!field.TrySetValue(target, *value, &error, &references)) {
                ENGINE_LOG_WARN(std::format("Undo: the field {} of {} could not be restored: {}", field.m_name, state.m_type, error));
            }
        }
    }

    EditorObjectState CaptureObjectState(GameObject& object) {
        EditorObjectState state;
        state.m_objectId = object.GetId();
        state.m_assets = std::make_shared<std::vector<std::shared_ptr<const void>>>();
        StateReferences references(object.GetScene(), *state.m_assets);
        JsonValue json = JsonValue::MakeObject();
        json.Set("active", JsonValue(object.IsActive()));
        const Transform& transform = object.GetTransform();
        JsonValue transformJson = JsonValue::MakeObject();
        transformJson.Set("position", ToJson(transform.GetLocalPosition()));
        const Quaternion& rotation = transform.GetLocalRotation();
        JsonValue rotationJson = JsonValue::MakeArray();
        for (const float value : { rotation.x, rotation.y, rotation.z, rotation.w }) {
            rotationJson.Add(JsonValue(value));
        }
        transformJson.Set("rotation", std::move(rotationJson));
        transformJson.Set("scale", ToJson(transform.GetLocalScale()));
        json.Set("transform", std::move(transformJson));
        JsonValue components = JsonValue::MakeArray();
        for (Component* component : object.GetComponents()) {
            if (component->IsPendingDestroy()) {
                continue;
            }
            const std::string_view type = component->GetTypeId().GetName();
            std::size_t index = 0;
            for (std::size_t i = 0; i < components.GetSize(); ++i) {
                index += components.At(i)->GetMemberString("type") == type ? 1 : 0;
            }
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("type", JsonValue(type));
            entry.Set("index", JsonValue(static_cast<std::int64_t>(index)));
            entry.Set("enabled", JsonValue(component->IsEnabled()));
            JsonValue fields = JsonValue::MakeObject();
            if (const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component->GetTypeId());
                registration != nullptr && registration->m_fields != nullptr) {
                const void* target = registration->m_toConstObject(*component);
                for (const FieldInfo& field : registration->m_fields->m_fields) {
                    if (field.m_isSaved && !field.m_isReadOnly) {
                        fields.Set(field.m_name, field.GetValue(target, &references));
                    }
                }
            }
            entry.Set("fields", std::move(fields));
            components.Add(std::move(entry));
        }
        json.Set("components", std::move(components));
        state.m_json = std::move(json);
        return state;
    }

    GameObject* ApplyObjectState(Scene& scene, const EditorObjectState& state) {
        GameObject* object = scene.FindById(state.m_objectId);
        if (object == nullptr || object->IsPendingDestroy()) {
            ENGINE_LOG_WARN("Undo: the object whose values were changed is not in the scene.");
            return nullptr;
        }
        StateReferences references(scene, *state.m_assets);
        if (const JsonValue* active = state.m_json.Find("active"); active != nullptr && active->IsBool() && active->GetBool() != object->IsActive()) {
            object->SetActive(active->GetBool());
        }
        if (const JsonValue* transformJson = state.m_json.Find("transform")) {
            Transform& transform = object->GetTransform();
            const Vector3 position = transform.GetLocalPosition();
            const Vector3 scale = transform.GetLocalScale();
            const Quaternion rotation = transform.GetLocalRotation();
            const JsonValue* positionJson = transformJson->Find("position");
            const JsonValue* rotationJson = transformJson->Find("rotation");
            const JsonValue* scaleJson = transformJson->Find("scale");
            transform.SetLocalPosition(Vector3(ReadNumber(positionJson, 0, position.x), ReadNumber(positionJson, 1, position.y), ReadNumber(positionJson, 2, position.z)));
            transform.SetLocalRotation(Quaternion(ReadNumber(rotationJson, 0, rotation.x), ReadNumber(rotationJson, 1, rotation.y), ReadNumber(rotationJson, 2, rotation.z),
                ReadNumber(rotationJson, 3, rotation.w)));
            transform.SetLocalScale(Vector3(ReadNumber(scaleJson, 0, scale.x), ReadNumber(scaleJson, 1, scale.y), ReadNumber(scaleJson, 2, scale.z)));
        }
        const JsonValue* components = state.m_json.Find("components");
        for (std::size_t i = 0; components != nullptr && components->IsArray() && i < components->GetSize(); ++i) {
            const JsonValue& entry = *components->At(i);
            const JsonValue* indexJson = entry.Find("index");
            Component* component = FindSameTypeComponent(*object, entry.GetMemberString("type"),
                indexJson != nullptr && indexJson->IsNumber() ? static_cast<std::size_t>(indexJson->GetNumber()) : 0);
            if (component == nullptr) {
                continue;
            }
            if (const JsonValue* enabled = entry.Find("enabled"); enabled != nullptr && enabled->IsBool() && enabled->GetBool() != component->IsEnabled()) {
                component->SetEnabled(enabled->GetBool());
            }
            const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component->GetTypeId());
            const JsonValue* fields = entry.Find("fields");
            if (registration == nullptr || registration->m_fields == nullptr || fields == nullptr) {
                continue;
            }
            void* target = registration->m_toObject(*component);
            for (const FieldInfo& field : registration->m_fields->m_fields) {
                const JsonValue* value = field.m_isSaved && !field.m_isReadOnly ? fields->Find(field.m_name) : nullptr;
                if (value == nullptr || field.GetValue(target, &references) == *value) {
                    continue; // 同じ値は入れない（セッターの働きを起こさない）
                }
                std::string error;
                if (!field.TrySetValue(target, *value, &error, &references)) {
                    ENGINE_LOG_WARN(std::format("Undo: the field {} of {} could not be restored: {}", field.m_name, component->GetTypeId().GetName(), error));
                }
            }
        }
        return object;
    }

    bool IsSameObjectState(const EditorObjectState& lhs, const EditorObjectState& rhs) {
        if (lhs.m_objectId != rhs.m_objectId) {
            return false;
        }
        if (lhs.m_json == rhs.m_json) {
            // 資産の番号は写しの中の順なので、同じ番号の資産が同じかも見る
            return lhs.m_assets->size() == rhs.m_assets->size() && *lhs.m_assets == *rhs.m_assets;
        }
        return false;
    }

    void PushObjectStateChange(EditorCommandHistory& history, EditorObjectState before, EditorObjectState after, std::string label, std::string labelEnglish) {
        if (IsSameObjectState(before, after)) {
            return;
        }
        const auto apply = [](Scene& scene, const EditorObjectState& state) {
            GameObject* object = ApplyObjectState(scene, state);
            return object != nullptr ? object->GetHandle() : GameObjectHandle{};
        };
        history.Push({ std::move(label), std::move(labelEnglish), [apply, before = std::move(before)](Scene& scene) { return apply(scene, before); },
            [apply, after = std::move(after)](Scene& scene) { return apply(scene, after); } });
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
