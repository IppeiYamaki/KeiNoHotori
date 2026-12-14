#include "Engine/DebugTools/SceneEditOperations.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Engine/Scene/EngineServices.h"
#include "Engine/DebugTools/EditorCommands.h"
#include "Engine/DebugTools/EditorObjectState.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/Components/PrefabInstance.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/ObjectId.h"
#include "Engine/Scene/Reflection/FieldInfo.h"
#include "Engine/Scene/Reflection/TypeRegistry.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Serialization/SceneFieldReferences.h"
#include "Engine/Scene/Serialization/SceneFile.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Json.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief ほかの物の欄が、木の中の物を指していた記録（消した物を元に戻すときに指し直す。問 5 の A）。
        struct FieldReferenceRecord final {
            ObjectId m_owner;       ///< 欄を持つ物
            std::string m_type;     ///< Component の型の名前
            std::size_t m_index = 0; ///< 同じ型の Component の何番目か
            std::string m_field;    ///< 欄の名前
            JsonValue m_value;      ///< 値の JSON（物の ID の文字）
        };

        /// @brief 物の木の、消す前の形（作り直すのに使う）。
        struct TreeSnapshot final {
            JsonValue m_json;                       ///< WriteObjectTreeJson の JSON
            ObjectId m_rootId;                      ///< 根の ID
            std::optional<ObjectId> m_parentId;     ///< 親の ID（根に置いていたら空）
            std::size_t m_siblingIndex = 0;         ///< 親の子の中の番号
            std::vector<FieldReferenceRecord> m_references; ///< 木の中の物を指していた、木の外の欄
        };

        /// @brief 木の物（根と子孫）。
        [[nodiscard]] std::vector<GameObject*> CollectTree(GameObject& root) {
            std::vector<GameObject*> objects;
            std::vector<Transform*> stack{ &root.GetTransform() };
            while (!stack.empty()) {
                Transform* transform = stack.back();
                stack.pop_back();
                objects.push_back(&transform->GetGameObject());
                for (Transform* child : transform->GetChildren()) {
                    stack.push_back(child);
                }
            }
            return objects;
        }

        /// @brief 欄が物を指しうるか（物の欄と、中身が物の Optional・Array）。構造体の中の物の欄は、最初の版では見ない（簡易）。
        [[nodiscard]] bool CanReferToObject(const FieldInfo& field) {
            return field.m_kind == FieldKind::Object ||
                ((field.m_kind == FieldKind::Optional || field.m_kind == FieldKind::Array) && field.m_elementKind == FieldKind::Object);
        }

        /// @brief object の中で、component と同じ型の Component の何番目か（取り除く予約の物は数えない）。
        [[nodiscard]] std::size_t FindSameTypeIndex(GameObject& object, const Component& component) {
            std::size_t index = 0;
            for (const Component* other : object.GetComponents()) {
                if (other == &component) {
                    return index;
                }
                if (!other->IsPendingDestroy() && other->GetTypeId() == component.GetTypeId()) {
                    ++index;
                }
            }
            return index;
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

        /// @brief 木の外の物の欄で、木の中の物を指している物を集める。
        [[nodiscard]] std::vector<FieldReferenceRecord> CollectReferencesToTree(Scene& scene, const std::vector<GameObject*>& tree) {
            std::vector<FieldReferenceRecord> records;
            std::unordered_set<const GameObject*> treeObjects(tree.begin(), tree.end());
            std::vector<std::string> treeIds;
            for (const GameObject* object : tree) {
                treeIds.push_back(FormatObjectId(object->GetId()));
            }
            SceneFieldReferences references(scene, &scene.GetServices().GetAssetManager());
            for (GameObject* object : scene.GetObjects()) {
                if (treeObjects.contains(object) || object->IsPendingDestroy()) {
                    continue;
                }
                for (Component* component : object->GetComponents()) {
                    if (component->IsPendingDestroy()) {
                        continue;
                    }
                    const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component->GetTypeId());
                    if (registration == nullptr || registration->m_fields == nullptr) {
                        continue;
                    }
                    const void* target = registration->m_toConstObject(*component);
                    for (const FieldInfo& field : registration->m_fields->m_fields) {
                        if (!field.m_isSaved || field.m_isReadOnly || !CanReferToObject(field)) {
                            continue;
                        }
                        JsonValue value = field.GetValue(target, &references);
                        const std::string text = WriteJson(value, JsonWriteStyle::Compact);
                        bool refersToTree = false;
                        for (const std::string& id : treeIds) {
                            refersToTree = refersToTree || text.find(id) != std::string::npos;
                        }
                        if (refersToTree) {
                            records.push_back({ object->GetId(), component->GetTypeId().GetName(), FindSameTypeIndex(*object, *component), field.m_name, std::move(value) });
                        }
                    }
                }
            }
            return records;
        }

        /// @brief 記録した欄を、今の Scene の同じ ID の物へ指し直す。
        void RestoreReferences(Scene& scene, const std::vector<FieldReferenceRecord>& records) {
            SceneFieldReferences references(scene, &scene.GetServices().GetAssetManager());
            for (const FieldReferenceRecord& record : records) {
                GameObject* owner = scene.FindById(record.m_owner);
                Component* component = owner != nullptr ? FindSameTypeComponent(*owner, record.m_type, record.m_index) : nullptr;
                const ComponentTypeRegistration* registration = component != nullptr ? TypeRegistry::FindComponent(component->GetTypeId()) : nullptr;
                if (registration == nullptr || registration->m_fields == nullptr) {
                    continue;
                }
                for (const FieldInfo& field : registration->m_fields->m_fields) {
                    if (field.m_name == record.m_field) {
                        std::string error;
                        if (!field.TrySetValue(registration->m_toObject(*component), record.m_value, &error, &references)) {
                            ENGINE_LOG_WARN(std::format("Undo: the field {} of {} could not be restored: {}", record.m_field, record.m_type, error));
                        }
                        break;
                    }
                }
            }
        }

        /// @brief 木の今の形を写す（消す前と、作った後）。
        [[nodiscard]] TreeSnapshot CaptureTree(Scene& scene, GameObject& root) {
            TreeSnapshot snapshot;
            snapshot.m_json = WriteObjectTreeJson(root);
            snapshot.m_rootId = root.GetId();
            if (const Transform* parent = root.GetTransform().FindParent()) {
                snapshot.m_parentId = parent->GetGameObject().GetId();
            }
            snapshot.m_siblingIndex = root.GetTransform().GetSiblingIndex();
            snapshot.m_references = CollectReferencesToTree(scene, CollectTree(root));
            return snapshot;
        }

        /// @brief 木を消す（ID を空けてから、破棄の予約。同じフレームに同じ ID で作り直せる）。
        void RemoveTree(Scene& scene, GameObject& root) {
            for (GameObject* object : CollectTree(root)) {
                scene.ReassignNewObjectId(*object);
            }
            scene.Destroy(root);
        }

        /// @brief 写した木を、同じ ID・同じ親・同じ並びで作り直し、指していた欄を指し直す。
        /// @return 作った根（作れなければ nullptr）
        GameObject* RestoreTree(Scene& scene, const TreeSnapshot& snapshot, const JsonValue* json = nullptr) {
            Transform* parent = nullptr;
            if (snapshot.m_parentId) {
                GameObject* parentObject = scene.FindById(*snapshot.m_parentId);
                if (parentObject == nullptr || parentObject->IsPendingDestroy()) {
                    ENGINE_LOG_WARN("Undo: the parent of the restored object is not in the scene; it is placed at the root.");
                }
                else {
                    parent = &parentObject->GetTransform();
                }
            }
            SceneReadReport report;
            GameObject* root = ReadObjectTreeJson(scene, json != nullptr ? *json : snapshot.m_json, ObjectTreeReadOptions{ parent, snapshot.m_siblingIndex, true }, report);
            if (root != nullptr) {
                RestoreReferences(scene, snapshot.m_references);
            }
            return root;
        }

        /// @brief 木を、別の JSON の形に入れ替える（同じ ID、同じ親と並び。指していた欄も指し直す。「プレハブを外す」と、その元に戻す）。
        GameObjectHandle ReplaceTree(Scene& scene, ObjectId rootId, const JsonValue& json) {
            GameObject* root = scene.FindById(rootId);
            if (root == nullptr || root->IsPendingDestroy()) {
                ENGINE_LOG_WARN("Undo: the object to replace is not in the scene.");
                return {};
            }
            const TreeSnapshot current = CaptureTree(scene, *root);
            RemoveTree(scene, *root);
            GameObject* replaced = RestoreTree(scene, current, &json);
            return replaced != nullptr ? replaced->GetHandle() : GameObjectHandle{};
        }

        /// @brief ID で物を探して木を消し、消す前の形を返す（作る・複製の元に戻すと、消すのやり直す）。
        std::optional<TreeSnapshot> RemoveTreeById(Scene& scene, ObjectId rootId) {
            GameObject* root = scene.FindById(rootId);
            if (root == nullptr || root->IsPendingDestroy()) {
                ENGINE_LOG_WARN("Undo: the object is not in the scene.");
                return std::nullopt;
            }
            TreeSnapshot snapshot = CaptureTree(scene, *root);
            RemoveTree(scene, *root);
            return snapshot;
        }

        /// @brief 作った木（作る・複製）を、元に戻すの列に積む。
        void PushCreatedTree(Scene& scene, EditorCommandHistory& history, GameObject& root, std::string label, std::string labelEnglish) {
            auto snapshot = std::make_shared<TreeSnapshot>(CaptureTree(scene, root));
            history.Push({ std::move(label), std::move(labelEnglish),
                [snapshot](Scene& target) {
                    if (std::optional<TreeSnapshot> removed = RemoveTreeById(target, snapshot->m_rootId)) {
                        *snapshot = std::move(*removed);
                    }
                    return GameObjectHandle{};
                },
                [snapshot](Scene& target) {
                    GameObject* restored = RestoreTree(target, *snapshot);
                    return restored != nullptr ? restored->GetHandle() : GameObjectHandle{};
                } });
        }

        /// @brief 作る物の、物の木の JSON（Scene のファイルの形。ID は仮の 1。複製と同じく新しい ID で作る）。
        [[nodiscard]] JsonValue MakeCreateTemplate(CreateObjectKind kind) {
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("id", JsonValue("0000000000000001"));
            JsonValue components = JsonValue::MakeArray();
            JsonValue materials = JsonValue::MakeArray();
            const auto addComponent = [&components](std::string_view type, JsonValue fields) {
                JsonValue component = JsonValue::MakeObject();
                component.Set("type", JsonValue(std::string(type)));
                component.Set("enabled", JsonValue(true));
                component.Set("fields", std::move(fields));
                components.Add(std::move(component));
            };
            const auto addMesh = [&](std::string_view mesh) {
                JsonValue material = JsonValue::MakeObject();
                material.Set("id", JsonValue("#m0"));
                JsonValue materialFields = JsonValue::MakeObject();
                JsonValue shader = JsonValue::MakeObject();
                shader.Set("standard", JsonValue("Lit"));
                materialFields.Set("shader", std::move(shader));
                material.Set("fields", std::move(materialFields));
                materials.Add(std::move(material));
                JsonValue fields = JsonValue::MakeObject();
                fields.Set("mesh", JsonValue(std::string(mesh)));
                JsonValue list = JsonValue::MakeArray();
                list.Add(JsonValue("#m0"));
                fields.Set("materials", std::move(list));
                addComponent("Engine::MeshRenderer", std::move(fields));
            };
            const auto addLight = [&](std::string_view type) {
                JsonValue fields = JsonValue::MakeObject();
                fields.Set("type", JsonValue(std::string(type)));
                addComponent("Engine::LightComponent", std::move(fields));
            };
            const auto setRotation = [&entry](double x, double w) {
                JsonValue transform = JsonValue::MakeObject();
                JsonValue rotation = JsonValue::MakeArray();
                for (const double value : { x, 0.0, 0.0, w }) {
                    rotation.Add(JsonValue(value));
                }
                transform.Set("rotation", std::move(rotation));
                entry.Set("transform", std::move(transform));
            };
            std::string_view name = "GameObject";
            switch (kind) {
            case CreateObjectKind::Empty: break;
            case CreateObjectKind::Cube: name = "Cube"; addMesh("builtin:cube"); break;
            case CreateObjectKind::Sphere: name = "Sphere"; addMesh("builtin:sphere"); break;
            case CreateObjectKind::Cylinder: name = "Cylinder"; addMesh("builtin:cylinder"); break;
            case CreateObjectKind::Plane: name = "Plane"; addMesh("builtin:plane"); break;
            case CreateObjectKind::Capsule: name = "Capsule"; addMesh("builtin:capsule"); break;
            case CreateObjectKind::DirectionalLight:
                // 斜め上から（50 度。見本の DataSample の Sun と同じ）
                name = "Directional Light";
                setRotation(0.4226183, 0.9063078);
                addLight("Directional");
                break;
            case CreateObjectKind::PointLight: name = "Point Light"; addLight("Point"); break;
            case CreateObjectKind::SpotLight:
                // 真下を向く
                name = "Spot Light";
                setRotation(0.7071068, 0.7071068);
                addLight("Spot");
                break;
            case CreateObjectKind::Camera: name = "Camera"; addComponent("Engine::CameraComponent", JsonValue::MakeObject()); break;
            }
            entry.Set("name", JsonValue(std::string(name)));
            entry.Set("active", JsonValue(true));
            entry.Set("components", std::move(components));
            JsonValue objects = JsonValue::MakeArray();
            objects.Add(std::move(entry));
            JsonValue data = JsonValue::MakeObject();
            data.Set("materials", std::move(materials));
            data.Set("objects", std::move(objects));
            JsonValue file = JsonValue::MakeObject();
            file.Set("format", JsonValue(std::string(kSceneFileFormat)));
            file.Set("version", JsonValue(static_cast<std::int64_t>(kSceneFileVersion)));
            file.Set("data", std::move(data));
            return file;
        }

        /// @brief 「Cube (2)」を「Cube」と 2 に分ける（番号が無ければ 0）。
        [[nodiscard]] std::pair<std::string_view, int> SplitNumberedName(std::string_view name) {
            if (name.size() >= 4 && name.back() == ')') {
                const std::size_t open = name.rfind(" (");
                if (open != std::string_view::npos && open + 2 < name.size() - 1) {
                    const std::string_view digits = name.substr(open + 2, name.size() - 1 - (open + 2));
                    int number = 0;
                    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), number);
                    if (error == std::errc() && end == digits.data() + digits.size() && number > 0) {
                        return { name.substr(0, open), number };
                    }
                }
            }
            return { name, 0 };
        }
    } // namespace

    const char* GetCreateObjectLabel(CreateObjectKind kind, DebugLanguage language) {
        switch (kind) {
        case CreateObjectKind::Empty: return SelectDebugText(language, "空の物###Create Empty", "Create Empty");
        case CreateObjectKind::Cube: return SelectDebugText(language, "立方体###Cube", "Cube");
        case CreateObjectKind::Sphere: return SelectDebugText(language, "球###Sphere", "Sphere");
        case CreateObjectKind::Cylinder: return SelectDebugText(language, "円柱###Cylinder", "Cylinder");
        case CreateObjectKind::Plane: return SelectDebugText(language, "平面###Plane", "Plane");
        case CreateObjectKind::Capsule: return SelectDebugText(language, "カプセル###Capsule", "Capsule");
        case CreateObjectKind::DirectionalLight: return SelectDebugText(language, "平行光###Directional Light", "Directional Light");
        case CreateObjectKind::PointLight: return SelectDebugText(language, "点光源###Point Light", "Point Light");
        case CreateObjectKind::SpotLight: return SelectDebugText(language, "スポット###Spot Light", "Spot Light");
        case CreateObjectKind::Camera: return SelectDebugText(language, "カメラ###Camera", "Camera");
        }
        return "?";
    }

    int GetCreateObjectGroup(CreateObjectKind kind) {
        switch (kind) {
        case CreateObjectKind::Cube:
        case CreateObjectKind::Sphere:
        case CreateObjectKind::Cylinder:
        case CreateObjectKind::Plane:
        case CreateObjectKind::Capsule: return 1;
        case CreateObjectKind::DirectionalLight:
        case CreateObjectKind::PointLight:
        case CreateObjectKind::SpotLight: return 2;
        case CreateObjectKind::Empty:
        case CreateObjectKind::Camera: return 0;
        }
        return 0;
    }

    bool IsPrefabInstanceRoot(const GameObject& object) { return object.FindComponent<PrefabInstance>() != nullptr; }

    bool IsInsidePrefabInstance(const GameObject& object) {
        for (const Transform* parent = object.GetTransform().FindParent(); parent != nullptr; parent = parent->FindParent()) {
            if (IsPrefabInstanceRoot(parent->GetGameObject())) {
                return true;
            }
        }
        return false;
    }

    std::string MakeDuplicateName(const GameObject& source) {
        const auto [base, number] = SplitNumberedName(source.GetName());
        // 兄弟（根なら根の物）の名前を集め、使われていない番号まで進める
        std::unordered_set<std::string> siblingNames;
        if (const Transform* parent = source.GetTransform().FindParent()) {
            for (const Transform* sibling : parent->GetChildren()) {
                siblingNames.insert(sibling->GetGameObject().GetName());
            }
        }
        else {
            for (const GameObject* object : source.GetScene().GetObjects()) {
                if (object->GetTransform().FindParent() == nullptr) {
                    siblingNames.insert(object->GetName());
                }
            }
        }
        int next = number + 1;
        std::string name = std::format("{} ({})", base, next);
        while (siblingNames.contains(name)) {
            name = std::format("{} ({})", base, ++next);
        }
        return name;
    }

    GameObjectHandle CreateSceneObject(Scene& scene, EditorCommandHistory& history, CreateObjectKind kind, GameObject* parent, const Vector3& worldPosition) {
        if (parent != nullptr && (parent->IsPendingDestroy() || IsInsidePrefabInstance(*parent) || IsPrefabInstanceRoot(*parent))) {
            ENGINE_LOG_WARN("Create: objects cannot be added inside a placed prefab. Unpack the prefab first.");
            return {};
        }
        SceneReadReport report;
        GameObject* root = ReadObjectTreeJson(scene, MakeCreateTemplate(kind), ObjectTreeReadOptions{ parent != nullptr ? &parent->GetTransform() : nullptr, std::nullopt, false }, report);
        if (root == nullptr) {
            return {};
        }
        if (parent == nullptr) {
            root->GetTransform().SetWorldPosition(worldPosition);
        }
        PushCreatedTree(scene, history, *root, std::format("作る（{}）", root->GetName()), std::format("Create {}", root->GetName()));
        return root->GetHandle();
    }

    bool DeleteSceneObject(Scene& scene, EditorCommandHistory& history, GameObject& object) {
        if (object.IsPendingDestroy()) {
            return false;
        }
        if (IsInsidePrefabInstance(object)) {
            ENGINE_LOG_WARN(std::format("Delete: \"{}\" is inside a placed prefab. Unpack the prefab first (right-click the prefab root > Unpack prefab).", object.GetName()));
            return false;
        }
        auto snapshot = std::make_shared<TreeSnapshot>(CaptureTree(scene, object));
        RemoveTree(scene, object);
        const std::string name = object.GetName();
        history.Push({ std::format("消す（{}）", name), std::format("Delete {}", name),
            [snapshot](Scene& target) {
                GameObject* restored = RestoreTree(target, *snapshot);
                return restored != nullptr ? restored->GetHandle() : GameObjectHandle{};
            },
            [snapshot](Scene& target) {
                if (std::optional<TreeSnapshot> removed = RemoveTreeById(target, snapshot->m_rootId)) {
                    *snapshot = std::move(*removed);
                }
                return GameObjectHandle{};
            } });
        return true;
    }

    GameObjectHandle DuplicateSceneObject(Scene& scene, EditorCommandHistory& history, GameObject& object) {
        if (object.IsPendingDestroy()) {
            return {};
        }
        if (IsInsidePrefabInstance(object)) {
            ENGINE_LOG_WARN(std::format("Duplicate: \"{}\" is inside a placed prefab. Unpack the prefab first.", object.GetName()));
            return {};
        }
        Transform* parent = object.GetTransform().FindParent();
        SceneReadReport report;
        GameObject* copy = ReadObjectTreeJson(scene, WriteObjectTreeJson(object), ObjectTreeReadOptions{ parent, object.GetTransform().GetSiblingIndex() + 1, false }, report);
        if (copy == nullptr) {
            return {};
        }
        copy->SetName(MakeDuplicateName(object));
        PushCreatedTree(scene, history, *copy, std::format("複製（{}）", object.GetName()), std::format("Duplicate {}", object.GetName()));
        return copy->GetHandle();
    }

    void RenameSceneObject(Scene& scene, EditorCommandHistory& history, GameObject& object, std::string name) {
        static_cast<void>(scene);
        if (name == object.GetName() || object.IsPendingDestroy()) {
            return;
        }
        const ObjectId id = object.GetId();
        std::string before = object.GetName();
        object.SetName(name);
        const auto setName = [id](Scene& target, const std::string& value) {
            GameObject* found = target.FindById(id);
            if (found == nullptr) {
                ENGINE_LOG_WARN("Undo: the renamed object is not in the scene.");
                return GameObjectHandle{};
            }
            found->SetName(value);
            return found->GetHandle();
        };
        history.Push({ std::format("名前を変える（{} → {}）", before, name), std::format("Rename {} to {}", before, name),
            [setName, before](Scene& target) { return setName(target, before); }, [setName, name](Scene& target) { return setName(target, name); } });
    }

    bool RenameCreatedSceneObject(Scene& scene, EditorCommandHistory& history, GameObject& object, std::string name, std::size_t undoCountAfterCreate) {
        if (name == object.GetName() || object.IsPendingDestroy()) {
            return false;
        }
        // 数だけでなく、最後の命令がこの物の「作る」かも見る（列が 100 個で溢れると、間に別の命令を積んでも数が変わらないため）
        const bool canMerge = undoCountAfterCreate > 0 && history.GetUndoCount() == undoCountAfterCreate &&
                              history.GetUndoLabel(DebugLanguage::Japanese) == std::format("作る（{}）", object.GetName());
        RenameSceneObject(scene, history, object, name);
        if (canMerge) {
            history.MergeLast(2, std::format("作る（{}）", name), std::format("Create {}", name));
        }
        return true;
    }

    void PushCreatedObject(Scene& scene, EditorCommandHistory& history, GameObject& root, std::string label, std::string labelEnglish) {
        PushCreatedTree(scene, history, root, std::move(label), std::move(labelEnglish));
    }

    GameObjectHandle PasteObjectTree(Scene& scene, EditorCommandHistory& history, const JsonValue& tree, GameObject* parent, std::optional<std::size_t> siblingIndex) {
        if (parent != nullptr && (parent->IsPendingDestroy() || IsPrefabInstanceRoot(*parent) || IsInsidePrefabInstance(*parent))) {
            ENGINE_LOG_WARN("Paste: objects cannot be pasted inside a placed prefab. Unpack the prefab first.");
            return {};
        }
        SceneReadReport report;
        GameObject* pasted = ReadObjectTreeJson(scene, tree, ObjectTreeReadOptions{ parent != nullptr ? &parent->GetTransform() : nullptr, siblingIndex, false }, report);
        if (pasted == nullptr) {
            return {};
        }
        PushCreatedTree(scene, history, *pasted, std::format("貼る（{}）", pasted->GetName()), std::format("Paste {}", pasted->GetName()));
        return pasted->GetHandle();
    }

    std::vector<GameObject*> FilterTopMostObjects(const std::vector<GameObject*>& objects) {
        std::unordered_set<const GameObject*> chosen(objects.begin(), objects.end());
        std::vector<GameObject*> topMost;
        for (GameObject* object : objects) {
            bool hasChosenAncestor = false;
            for (const Transform* parent = object->GetTransform().FindParent(); parent != nullptr && !hasChosenAncestor; parent = parent->FindParent()) {
                hasChosenAncestor = chosen.contains(&parent->GetGameObject());
            }
            if (!hasChosenAncestor && std::find(topMost.begin(), topMost.end(), object) == topMost.end()) {
                topMost.push_back(object);
            }
        }
        return topMost;
    }

    bool CanEditComponents(const GameObject& object) { return !object.IsPendingDestroy() && !IsPrefabInstanceRoot(object) && !IsInsidePrefabInstance(object); }

    Component* AddSceneComponent(Scene& scene, EditorCommandHistory& history, GameObject& object, std::string_view typeName) {
        static_cast<void>(scene);
        if (!CanEditComponents(object)) {
            ENGINE_LOG_WARN(std::format("Add component: \"{}\" is a placed prefab or inside one. Unpack the prefab first.", object.GetName()));
            return nullptr;
        }
        Component* added = TypeRegistry::AddComponentByName(object, typeName);
        if (added == nullptr) {
            return nullptr;
        }
        const ObjectId id = object.GetId();
        const std::string type(typeName);
        std::size_t sameTypeIndex = 0;
        for (const Component* component : object.GetComponents()) {
            sameTypeIndex += component != added && !component->IsPendingDestroy() && component->GetTypeId() == added->GetTypeId() ? 1 : 0;
        }
        auto state = std::make_shared<EditorComponentState>(CaptureComponentState(*added));
        history.Push({ std::format("Component を足す（{}）", type), std::format("Add component {}", type),
            [id, type, sameTypeIndex, state](Scene& target) {
                GameObject* owner = target.FindById(id);
                Component* component = owner != nullptr ? FindSameTypeComponent(*owner, type, sameTypeIndex) : nullptr;
                if (component == nullptr) {
                    ENGINE_LOG_WARN("Undo: the added component is not on the object.");
                    return owner != nullptr ? owner->GetHandle() : GameObjectHandle{};
                }
                *state = CaptureComponentState(*component);
                owner->RemoveComponent(*component);
                return owner->GetHandle();
            },
            [id, type, state](Scene& target) {
                GameObject* owner = target.FindById(id);
                if (owner == nullptr) {
                    ENGINE_LOG_WARN("Redo: the object is not in the scene.");
                    return GameObjectHandle{};
                }
                if (Component* component = TypeRegistry::AddComponentByName(*owner, type)) {
                    ApplyComponentState(target, *component, *state);
                }
                return owner->GetHandle();
            } });
        return added;
    }

    bool RemoveSceneComponent(Scene& scene, EditorCommandHistory& history, Component& component) {
        static_cast<void>(scene);
        GameObject& object = component.GetGameObject();
        if (component.IsPendingDestroy() || !CanEditComponents(object)) {
            ENGINE_LOG_WARN(std::format("Remove component: the components of \"{}\" cannot be removed (a placed prefab or inside one). Unpack the prefab first.", object.GetName()));
            return false;
        }
        const ObjectId id = object.GetId();
        const std::string type = component.GetTypeId().GetName();
        const std::size_t position = object.FindComponentIndex(component);
        std::size_t sameTypeIndex = 0;
        for (const Component* other : object.GetComponents()) {
            if (other == &component) {
                break;
            }
            sameTypeIndex += !other->IsPendingDestroy() && other->GetTypeId() == component.GetTypeId() ? 1 : 0;
        }
        auto state = std::make_shared<EditorComponentState>(CaptureComponentState(component));
        object.RemoveComponent(component);
        history.Push({ std::format("Component を外す（{}）", type), std::format("Remove component {}", type),
            [id, type, position, state](Scene& target) {
                GameObject* owner = target.FindById(id);
                if (owner == nullptr) {
                    ENGINE_LOG_WARN("Undo: the object is not in the scene.");
                    return GameObjectHandle{};
                }
                if (Component* restored = TypeRegistry::AddComponentByName(*owner, type)) {
                    ApplyComponentState(target, *restored, *state);
                    owner->MoveComponent(*restored, position);
                }
                return owner->GetHandle();
            },
            [id, type, sameTypeIndex, state](Scene& target) {
                GameObject* owner = target.FindById(id);
                Component* removed = owner != nullptr ? FindSameTypeComponent(*owner, type, sameTypeIndex) : nullptr;
                if (removed == nullptr) {
                    ENGINE_LOG_WARN("Redo: the component is not on the object.");
                    return owner != nullptr ? owner->GetHandle() : GameObjectHandle{};
                }
                *state = CaptureComponentState(*removed);
                owner->RemoveComponent(*removed);
                return owner->GetHandle();
            } });
        return true;
    }

    bool MoveSceneComponent(Scene& scene, EditorCommandHistory& history, Component& component, std::size_t index) {
        static_cast<void>(scene);
        GameObject& object = component.GetGameObject();
        const std::size_t from = object.FindComponentIndex(component);
        const std::size_t count = object.GetComponents().size();
        if (component.IsPendingDestroy() || !CanEditComponents(object) || index >= count || index == from) {
            return false;
        }
        object.MoveComponent(component, index);
        const ObjectId id = object.GetId();
        const std::string type = component.GetTypeId().GetName();
        const auto move = [id](Scene& target, std::size_t source, std::size_t destination) {
            GameObject* owner = target.FindById(id);
            if (owner == nullptr) {
                ENGINE_LOG_WARN("Undo: the object is not in the scene.");
                return GameObjectHandle{};
            }
            const std::vector<Component*> components = owner->GetComponents();
            if (source < components.size()) {
                owner->MoveComponent(*components[source], destination);
            }
            return owner->GetHandle();
        };
        history.Push({ std::format("Component を動かす（{}）", type), std::format("Move component {}", type),
            [move, from, index](Scene& target) { return move(target, index, from); }, [move, from, index](Scene& target) { return move(target, from, index); } });
        return true;
    }

    namespace {
        /// @brief 物の置き場所（親、兄弟の中の番号、Transform の値。親を替える命令の前と後）。
        struct ObjectPlacement final {
            std::optional<ObjectId> m_parentId;
            std::size_t m_siblingIndex = 0;
            EditorObjectState m_values;
        };

        [[nodiscard]] ObjectPlacement CapturePlacement(GameObject& object) {
            ObjectPlacement placement;
            if (const Transform* parent = object.GetTransform().FindParent()) {
                placement.m_parentId = parent->GetGameObject().GetId();
            }
            placement.m_siblingIndex = object.GetTransform().GetSiblingIndex();
            placement.m_values = CaptureObjectState(object);
            return placement;
        }

        GameObjectHandle ApplyPlacement(Scene& scene, const ObjectPlacement& placement) {
            GameObject* object = scene.FindById(placement.m_values.m_objectId);
            if (object == nullptr) {
                ENGINE_LOG_WARN("Undo: the moved object is not in the scene.");
                return {};
            }
            GameObject* parent = placement.m_parentId ? scene.FindById(*placement.m_parentId) : nullptr;
            if (placement.m_parentId && parent == nullptr) {
                ENGINE_LOG_WARN("Undo: the parent of the moved object is not in the scene; it is placed at the root.");
            }
            object->GetTransform().SetParent(parent != nullptr ? &parent->GetTransform() : nullptr, false);
            object->GetTransform().SetSiblingIndex(placement.m_siblingIndex); // 親が無ければ、根の並びの中の番号
            static_cast<void>(ApplyObjectState(scene, placement.m_values));
            return object->GetHandle();
        }

        /// @brief ancestor が object 自身か、その祖先か。
        [[nodiscard]] bool IsSelfOrAncestor(const GameObject& ancestor, const GameObject& object) {
            for (const Transform* transform = &object.GetTransform(); transform != nullptr; transform = transform->FindParent()) {
                if (&transform->GetGameObject() == &ancestor) {
                    return true;
                }
            }
            return false;
        }
    } // namespace

    bool ReparentSceneObject(Scene& scene, EditorCommandHistory& history, GameObject& object, GameObject* newParent, std::optional<std::size_t> siblingIndex) {
        static_cast<void>(scene);
        if (object.IsPendingDestroy() || (newParent != nullptr && newParent->IsPendingDestroy())) {
            return false;
        }
        if (newParent != nullptr && IsSelfOrAncestor(object, *newParent)) {
            ENGINE_LOG_WARN(std::format("Move: \"{}\" cannot be placed under itself or its children.", object.GetName()));
            return false;
        }
        if (IsInsidePrefabInstance(object) || (newParent != nullptr && (IsPrefabInstanceRoot(*newParent) || IsInsidePrefabInstance(*newParent)))) {
            ENGINE_LOG_WARN(std::format("Move: objects cannot be moved into or out of a placed prefab (\"{}\"). Unpack the prefab first.", object.GetName()));
            return false;
        }
        ObjectPlacement before = CapturePlacement(object);
        Transform* const parentTransform = newParent != nullptr ? &newParent->GetTransform() : nullptr;
        object.GetTransform().SetParent(parentTransform, true);
        if (parentTransform != nullptr && siblingIndex) {
            object.GetTransform().SetSiblingIndex(*siblingIndex);
        }
        ObjectPlacement after = CapturePlacement(object);
        if (before.m_parentId == after.m_parentId && before.m_siblingIndex == after.m_siblingIndex) {
            return false; // 同じ所（Transform も変わらない）
        }
        const std::string name = object.GetName();
        history.Push({ std::format("親を替える（{}）", name), std::format("Reparent {}", name), [before](Scene& target) { return ApplyPlacement(target, before); },
            [after](Scene& target) { return ApplyPlacement(target, after); } });
        return true;
    }

    GameObjectHandle UnpackPrefabInstance(Scene& scene, EditorCommandHistory& history, GameObject& root) {
        if (!IsPrefabInstanceRoot(root) || root.IsPendingDestroy()) {
            return {};
        }
        const ObjectId id = root.GetId();
        const JsonValue before = WriteObjectTreeJson(root);
        const JsonValue after = WriteObjectTreeJson(root, nullptr, true);
        const std::string name = root.GetName();
        const GameObjectHandle unpacked = ReplaceTree(scene, id, after);
        history.Push({ std::format("プレハブを外す（{}）", name), std::format("Unpack prefab {}", name), [id, before](Scene& target) { return ReplaceTree(target, id, before); },
            [id, after](Scene& target) { return ReplaceTree(target, id, after); } });
        return unpacked;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
