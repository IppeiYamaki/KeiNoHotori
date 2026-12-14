#include "Engine/Scene/Serialization/SceneFile.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/ComponentTypeId.h"
#include "Engine/Scene/Components/Animator.h"
#include "Engine/Scene/Components/MissingComponent.h"
#include "Engine/Scene/Components/PrefabInstance.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/ObjectId.h"
#include "Engine/Scene/PrefabLibrary.h"
#include "Engine/Scene/Reflection/EngineFields.h"
#include "Engine/Scene/Reflection/FieldJson.h"
#include "Engine/Scene/Reflection/MaterialFields.h"
#include "Engine/Scene/Reflection/TypeRegistry.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Serialization/MaterialFile.h"
#include "Engine/Scene/Serialization/SceneFieldReferences.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Scene/UiLayout.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        // 包みと物の JSON の鍵
        constexpr std::string_view kFormatKey = "format";
        constexpr std::string_view kVersionKey = "version";
        constexpr std::string_view kDataKey = "data";
        constexpr std::string_view kSettingsKey = "settings";
        constexpr std::string_view kUiCanvasKey = "uiCanvas";
        constexpr std::string_view kReferenceResolutionKey = "referenceResolution";
        constexpr std::string_view kMatchWidthOrHeightKey = "matchWidthOrHeight";
        constexpr std::string_view kObjectsKey = "objects";
        constexpr std::string_view kIdKey = "id";
        constexpr std::string_view kParentKey = "parent";
        constexpr std::string_view kTransformKey = "transform";
        constexpr std::string_view kComponentsKey = "components";
        constexpr std::string_view kTypeKey = "type";
        constexpr std::string_view kEnabledKey = "enabled";
        constexpr std::string_view kFieldsKey = "fields";
        constexpr std::string_view kMaterialsKey = "materials";
        // 置いた物と差分の鍵（エンジン化の E2 ⑥）
        constexpr std::string_view kPrefabKey = "prefab";
        constexpr std::string_view kOverridesKey = "overrides";
        constexpr std::string_view kObjectKey = "object";
        constexpr std::string_view kComponentKey = "component";
        constexpr std::string_view kFieldKey = "field";
        constexpr std::string_view kValueKey = "value";
        /// @brief 差分の "component" の、名前と有効（GameObject の欄の表）と Transform の欄の表の名前。
        constexpr std::string_view kGameObjectComponentKey = "GameObject";
        constexpr std::string_view kTransformComponentKey = "Transform";
        /// @brief 差分の値の中で、プレハブの中の Material を指す参照の頭（"#p<番号>"。Scene の中の Material の "#m<番号>" と分ける）。
        constexpr std::string_view kPrefabMaterialPrefix = "#p";
        /// @brief 名前の無い物の名前（ファイルに "name" が無いとき）。
        constexpr std::string_view kDefaultObjectName = "GameObject";

        /// @brief Transform と GameObject の欄の表（作るのは 1 回だけ）。
        [[nodiscard]] const FieldList& GetTransformFields() {
            static const FieldList fields = MakeTransformFields();
            return fields;
        }

        [[nodiscard]] const FieldList& GetGameObjectFields() {
            static const FieldList fields = MakeGameObjectFields();
            return fields;
        }

        /// @brief 物の文の名前（ログの文に付ける）。
        [[nodiscard]] std::string DescribeObject(const GameObject& object) { return std::format("GameObject \"{}\" ({})", object.GetName(), FormatObjectId(object.GetId())); }

        //============================================================
        // 書く
        //============================================================

        /// @brief Component 1 つを書く（登録の無い型は書かずに false）。
        [[nodiscard]] bool TryWriteComponent(const Component& component, SceneFieldReferences& references, JsonValue& outJson) {
            if (component.GetTypeId() == ComponentTypeId::Get<MissingComponent>()) {
                // 登録の無い型は、ファイルにあった JSON をそのまま書き戻す（有効だけは今の値）
                const auto& missing = static_cast<const MissingComponent&>(component);
                outJson = missing.GetOriginalJson();
                outJson.Set(kEnabledKey, JsonValue(component.IsEnabled()));
                return true;
            }
            if (TypeRegistry::FindComponent(component.GetTypeId()) == nullptr) {
                return false;
            }
            outJson = JsonValue::MakeObject();
            outJson.Set(kTypeKey, JsonValue(std::string_view(component.GetTypeId().GetName())));
            outJson.Set(kEnabledKey, JsonValue(component.IsEnabled()));
            references.SetCurrentOwner(std::format("{} / {}", DescribeObject(component.GetGameObject()), component.GetTypeId().GetName()));
            outJson.Set(kFieldsKey, WriteComponentFields(component, &references));
            // コードで作った骨の表の Animator は、モデルの欄が null になる（欄の読み手は「無し」と区別できないので、ここで書けなかった物に入れる）
            if (component.GetTypeId() == ComponentTypeId::Get<Animator>()) {
                const auto& animator = static_cast<const Animator&>(component);
                if (animator.FindSkeleton() != nullptr && animator.GetModel() == nullptr) {
                    references.SetCurrentField("model");
                    references.NoteUnwrittenAsset();
                }
            }
            return true;
        }

        /// @brief Scene の設定（UI の基準の解像度と合わせ方）を書く。
        [[nodiscard]] JsonValue WriteSettings(const Scene& scene) {
            const UiCanvasSettings& canvas = scene.GetUiCanvasSettings();
            JsonValue resolution = JsonValue::MakeArray();
            resolution.Add(JsonValue(canvas.m_referenceResolution.x));
            resolution.Add(JsonValue(canvas.m_referenceResolution.y));
            JsonValue uiCanvas = JsonValue::MakeObject();
            uiCanvas.Set(kReferenceResolutionKey, std::move(resolution));
            uiCanvas.Set(kMatchWidthOrHeightKey, JsonValue(canvas.m_matchWidthOrHeight));
            JsonValue settings = JsonValue::MakeObject();
            settings.Set(kUiCanvasKey, std::move(uiCanvas));
            return settings;
        }

        //============================================================
        // 読む
        //============================================================

        /// @brief 読めなかった物の文を、結果とログに足す。
        void AddWarning(SceneReadReport& report, std::string message) {
            ENGINE_LOG_WARN(message);
            report.m_warnings.push_back(std::move(message));
        }

        /// @brief 欄の表の読み込みの Warn を、結果に足す（ログは ReadFieldsFromJson が出している）。
        void AppendFieldWarnings(SceneReadReport& report, FieldReadReport&& fieldReport) {
            for (std::string& warning : fieldReport.m_warnings) {
                report.m_warnings.push_back(std::move(warning));
            }
        }

        /// @brief Scene の設定を読む（無い・形が違う値は今のまま）。
        void ReadSettings(Scene& scene, const JsonValue& settings, SceneReadReport& report) {
            const JsonValue* uiCanvas = settings.Find(kUiCanvasKey);
            if (uiCanvas == nullptr) {
                return;
            }
            UiCanvasSettings canvas = scene.GetUiCanvasSettings();
            if (const JsonValue* resolution = uiCanvas->Find(kReferenceResolutionKey)) {
                const JsonValue* x = resolution->At(0);
                const JsonValue* y = resolution->At(1);
                if (resolution->IsArray() && resolution->GetSize() == 2 && x->IsNumber() && y->IsNumber()) {
                    canvas.m_referenceResolution = Vector2(static_cast<float>(x->GetNumber()), static_cast<float>(y->GetNumber()));
                }
                else {
                    AddWarning(report, "Scene file: settings.uiCanvas.referenceResolution must be an array of 2 numbers; it is ignored.");
                }
            }
            if (const JsonValue* match = uiCanvas->Find(kMatchWidthOrHeightKey)) {
                if (match->IsNumber()) {
                    canvas.m_matchWidthOrHeight = static_cast<float>(match->GetNumber());
                }
                else {
                    AddWarning(report, "Scene file: settings.uiCanvas.matchWidthOrHeight must be a number; it is ignored.");
                }
            }
            if (IsValidUiCanvasSettings(canvas)) {
                scene.SetUiCanvasSettings(canvas);
            }
            else {
                AddWarning(report, "Scene file: settings.uiCanvas is out of range (the reference resolution must be greater than 0 and the match must be 0 to 1); it is ignored.");
            }
        }

        /// @brief 資産の参照 1 つを、裏読みの頼みにして足す（重なりは足さない）。
        void AddAssetRequest(AssetKind kind, const JsonValue& value, std::vector<AssetRequest>& outRequests) {
            if (!value.IsString()) {
                return; // フォントとシェーダー（オブジェクト）と無し
            }
            std::string_view text = value.GetString();
            constexpr std::string_view kBuiltinPrefix = "builtin:";
            constexpr std::string_view kDataSuffix = "?data";
            constexpr std::string_view kEmbeddedMarker = "#images/";
            if (text.empty() || text.starts_with(kBuiltinPrefix)) {
                return;
            }
            AssetRequest request;
            switch (kind) {
            case AssetKind::Texture: request.m_kind = AssetRequestKind::Texture; break;
            case AssetKind::Mesh: request.m_kind = AssetRequestKind::Mesh; break;
            case AssetKind::Motion: request.m_kind = AssetRequestKind::Motion; break;
            case AssetKind::Sound: request.m_kind = AssetRequestKind::Sound; break;
            default: return;
            }
            if (kind == AssetKind::Texture) {
                if (text.ends_with(kDataSuffix)) {
                    text.remove_suffix(kDataSuffix.size());
                    request.m_textureColorSpace = TextureColorSpace::Data;
                }
                if (const std::size_t marker = text.rfind(kEmbeddedMarker); marker != std::string_view::npos) {
                    text = text.substr(0, marker); // 埋め込みの画像は、モデルの頼みが一緒に解く
                    request.m_kind = AssetRequestKind::Model;
                    request.m_textureColorSpace = kDefaultTextureColorSpace;
                }
            }
            const std::optional<std::filesystem::path> path = TryUtf8ToPath(text);
            if (!path || path->empty()) {
                return;
            }
            request.m_path = *path;
            const bool isKnown = std::ranges::any_of(outRequests, [&request](const AssetRequest& other) {
                return other.m_kind == request.m_kind && other.m_path == request.m_path && other.m_textureColorSpace == request.m_textureColorSpace;
            });
            if (!isKnown) {
                outRequests.push_back(std::move(request));
            }
        }

        /// @brief 欄の値（ファイルの形）の中の資産を集める（Optional・配列・構造体の中も）。
        void CollectFieldRequests(const FieldInfo& field, FieldKind kind, const JsonValue& value, std::vector<AssetRequest>& outRequests) {
            switch (kind) {
            case FieldKind::Asset:
                AddAssetRequest(field.m_assetKind, value, outRequests);
                break;
            case FieldKind::Optional:
                if (!value.IsNull()) {
                    CollectFieldRequests(field, field.m_elementKind, value, outRequests);
                }
                break;
            case FieldKind::Array:
                for (std::size_t i = 0; value.IsArray() && i < value.GetSize(); ++i) {
                    CollectFieldRequests(field, field.m_elementKind, *value.At(i), outRequests);
                }
                break;
            case FieldKind::Struct:
                if (field.m_struct != nullptr && value.IsObject()) {
                    for (const FieldInfo& sub : field.m_struct->m_fields) {
                        if (const JsonValue* member = value.Find(sub.m_name)) {
                            CollectFieldRequests(sub, sub.m_kind, *member, outRequests);
                        }
                    }
                }
                break;
            default:
                break;
            }
        }

        /// @brief Scene のファイルの "materials" を、並びの順の Material の列にする（読めない物は nullptr。指す欄は Warn で無しになる）。
        [[nodiscard]] std::vector<std::shared_ptr<Material>> ReadSceneMaterials(const JsonValue& materials, SceneFieldReferences& references, SceneReadReport& report) {
            std::vector<std::shared_ptr<Material>> result;
            if (!materials.IsArray()) {
                AddWarning(report, "Scene file: \"materials\" is not an array; no materials are read.");
                return result;
            }
            result.reserve(materials.GetSize());
            for (std::size_t i = 0; i < materials.GetSize(); ++i) {
                const JsonValue& entry = *materials.At(i);
                const std::string id = SceneFieldReferences::FormatSceneMaterialReference(i);
                const JsonValue* fields = entry.IsObject() ? entry.Find(kFieldsKey) : nullptr;
                if (fields == nullptr || !fields->IsObject()) {
                    AddWarning(report, std::format("Scene file: materials[{}] has no \"fields\" object; the fields that refer to {} are left empty.", i, id));
                    result.push_back(nullptr);
                    continue;
                }
                // 番号は並びで決まる（"id" は読む人のための写し。違えば知らせて、並びの番号を使う）
                if (entry.GetMemberString(kIdKey, id) != id) {
                    AddWarning(report, std::format("Scene file: materials[{}] has the id \"{}\", but its position makes it {}; {} is used.", i, entry.GetMemberString(kIdKey), id, id));
                }
                FieldReadReport fieldReport;
                result.push_back(CreateMaterialFromFields(*fields, references, std::format("Scene file material {}", id), &fieldReport));
                AppendFieldWarnings(report, std::move(fieldReport));
            }
            return result;
        }

        /// @brief プレハブの中の値の口（物はプレハブの中の ID、Material はプレハブの "#m<番号>"。置いた物の値とプレハブの値を比べるとき、プレハブの値を入れるとき）。
        /// @note  置いた物の外の物は Scene の ID、プレハブの外の資産は AssetManager で行き来する。
        class PrefabReferences final : public IFieldReferenceResolver {
        public:
            PrefabReferences(const Scene& scene, AssetManager* assets, const PrefabAsset& asset, std::vector<PrefabInstance::Entry> entries)
                : m_scene(&scene), m_assets(assets), m_asset(&asset), m_entries(std::move(entries)) {}

            [[nodiscard]] JsonValue WriteAssetReference(AssetKind kind, const std::shared_ptr<const void>& asset) override {
                if (kind == AssetKind::Material) {
                    for (std::size_t i = 0; i < m_asset->m_materials.size(); ++i) {
                        if (m_asset->m_materials[i].get() == asset.get()) {
                            return JsonValue(SceneFieldReferences::FormatSceneMaterialReference(i));
                        }
                    }
                }
                return m_assets != nullptr ? m_assets->FindAssetReference(kind, asset.get()) : JsonValue(nullptr);
            }

            [[nodiscard]] std::shared_ptr<const void> ReadAssetReference(AssetKind kind, const JsonValue& reference) override {
                if (kind == AssetKind::Material && reference.IsString() && reference.GetString().starts_with("#m")) {
                    const std::size_t index = ParseMaterialNumber(reference.GetString().substr(2));
                    if (index == 0 || index > m_asset->m_materials.size() || m_asset->m_materials[index - 1] == nullptr) {
                        ENGINE_LOG_WARN(std::format("the material {} is not in the prefab {}; the field is left empty.", reference.GetString(), m_asset->m_path));
                        return nullptr;
                    }
                    return m_asset->m_materials[index - 1];
                }
                if (m_assets == nullptr) {
                    return nullptr;
                }
                return m_assets->LoadAssetReference(kind, reference);
            }

            [[nodiscard]] JsonValue WriteObjectReference(GameObjectHandle handle) override {
                const GameObject* object = m_scene->Resolve(handle);
                if (object == nullptr) {
                    return JsonValue(nullptr);
                }
                for (const PrefabInstance::Entry& entry : m_entries) {
                    if (entry.m_object == handle) {
                        return JsonValue(FormatObjectId(entry.m_prefabId));
                    }
                }
                return JsonValue(FormatObjectId(object->GetId()));
            }

            [[nodiscard]] std::optional<GameObjectHandle> ReadObjectReference(const JsonValue& reference) override {
                const std::optional<ObjectId> id = reference.IsString() ? ParseObjectId(reference.GetString()) : std::nullopt;
                if (!id) {
                    return std::nullopt;
                }
                for (const PrefabInstance::Entry& entry : m_entries) {
                    if (entry.m_prefabId == *id) {
                        return entry.m_object;
                    }
                }
                const GameObject* object = m_scene->FindById(*id);
                return object != nullptr ? object->GetHandle() : GameObjectHandle();
            }

            /// @brief "#m" や "#p" の後ろの番号（1 から。形が違えば 0）。
            [[nodiscard]] static std::size_t ParseMaterialNumber(std::string_view number) {
                std::size_t index = 0;
                const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), index);
                return number.empty() || error != std::errc{} || end != number.data() + number.size() ? 0 : index;
            }

        private:
            const Scene* m_scene = nullptr;
            AssetManager* m_assets = nullptr;
            const PrefabAsset* m_asset = nullptr;
            std::vector<PrefabInstance::Entry> m_entries;
        };

        /// @brief 差分の値の口（物と資産と Scene の中の Material は Scene の口。プレハブの中の Material は "#p<番号>"。置いた物の差分を書くとき、当てるとき）。
        class OverrideReferences final : public IFieldReferenceResolver {
        public:
            OverrideReferences(IFieldReferenceResolver& scene, const PrefabAsset& asset) : m_scene(&scene), m_asset(&asset) {}

            [[nodiscard]] JsonValue WriteAssetReference(AssetKind kind, const std::shared_ptr<const void>& asset) override {
                if (kind == AssetKind::Material) {
                    for (std::size_t i = 0; i < m_asset->m_materials.size(); ++i) {
                        if (m_asset->m_materials[i].get() == asset.get()) {
                            return JsonValue(std::format("{}{}", kPrefabMaterialPrefix, i + 1));
                        }
                    }
                }
                return m_scene->WriteAssetReference(kind, asset);
            }

            [[nodiscard]] std::shared_ptr<const void> ReadAssetReference(AssetKind kind, const JsonValue& reference) override {
                if (kind == AssetKind::Material && reference.IsString() && reference.GetString().starts_with(kPrefabMaterialPrefix)) {
                    const std::size_t index = PrefabReferences::ParseMaterialNumber(reference.GetString().substr(kPrefabMaterialPrefix.size()));
                    if (index == 0 || index > m_asset->m_materials.size() || m_asset->m_materials[index - 1] == nullptr) {
                        ENGINE_LOG_WARN(std::format("the material {} is not in the prefab {}; the field is left empty.", reference.GetString(), m_asset->m_path));
                        return nullptr;
                    }
                    return m_asset->m_materials[index - 1];
                }
                return m_scene->ReadAssetReference(kind, reference);
            }

            [[nodiscard]] JsonValue WriteObjectReference(GameObjectHandle handle) override { return m_scene->WriteObjectReference(handle); }
            [[nodiscard]] std::optional<GameObjectHandle> ReadObjectReference(const JsonValue& reference) override { return m_scene->ReadObjectReference(reference); }
            void SetCurrentField(std::string_view fieldName) override { m_scene->SetCurrentField(fieldName); }

        private:
            IFieldReferenceResolver* m_scene = nullptr;
            const PrefabAsset* m_asset = nullptr;
        };

        /// @brief Component の欄の表の値（保存する欄。名前と前の名前で引く）。
        [[nodiscard]] const JsonValue* FindFieldValue(const FieldInfo& field, const JsonValue& fields) {
            const JsonValue* value = fields.Find(field.m_name);
            for (std::size_t n = 0; value == nullptr && n < field.m_formerNames.size(); ++n) {
                value = fields.Find(field.m_formerNames[n]);
            }
            return value;
        }

        /// @brief 物の、型の名前が typeName の index 番目の Component（取り除く予約の物は数えない。無ければ nullptr）。
        [[nodiscard]] const Component* FindNthComponent(const GameObject& object, std::string_view typeName, std::size_t index) {
            std::size_t count = 0;
            for (const Component* component : object.GetComponents()) {
                if (component->IsPendingDestroy() || std::string_view(component->GetTypeId().GetName()) != typeName) {
                    continue;
                }
                if (count++ == index) {
                    return component;
                }
            }
            return nullptr;
        }

        /// @brief Component が、物の同じ型の中で何番目か（取り除く予約の物は数えない）。
        [[nodiscard]] std::size_t FindComponentIndex(const Component& target) {
            std::size_t count = 0;
            for (const Component* component : std::as_const(target.GetGameObject()).GetComponents()) {
                if (component == &target) {
                    return count;
                }
                if (!component->IsPendingDestroy() && component->GetTypeId() == target.GetTypeId()) {
                    ++count;
                }
            }
            return count;
        }

        /// @brief プレハブの JSON の、ID が prefabId の物（無ければ nullptr）。
        [[nodiscard]] const JsonValue* FindPrefabObject(const PrefabAsset& asset, ObjectId prefabId) {
            const JsonValue* objects = asset.m_json.Find(kDataKey)->Find(kObjectsKey);
            for (std::size_t i = 0; i < objects->GetSize(); ++i) {
                const JsonValue* idJson = objects->At(i)->Find(kIdKey);
                if (idJson != nullptr && idJson->IsString() && ParseObjectId(idJson->GetString()) == prefabId) {
                    return objects->At(i);
                }
            }
            return nullptr;
        }

        /// @brief プレハブの物の JSON の、型の名前が typeName の index 番目の Component の JSON（無ければ nullptr）。
        [[nodiscard]] const JsonValue* FindPrefabComponent(const JsonValue& prefabObject, std::string_view typeName, std::size_t index) {
            const JsonValue* components = prefabObject.Find(kComponentsKey);
            std::size_t count = 0;
            for (std::size_t i = 0; components != nullptr && components->IsArray() && i < components->GetSize(); ++i) {
                if (components->At(i)->GetMemberString(kTypeKey) == typeName && count++ == index) {
                    return components->At(i);
                }
            }
            return nullptr;
        }

        /// @brief Component の差分の鍵（"<型の名前>#<同じ型の中の番号>"）。
        [[nodiscard]] std::string MakeComponentKey(std::string_view typeName, std::size_t index) { return std::format("{}#{}", typeName, index); }

        /// @brief Scene のファイルを書く間の値。
        struct WriteContext final {
            const Scene* m_scene = nullptr;
            std::unordered_set<const GameObject*> m_listed;
            SceneFieldReferences* m_references = nullptr;
            JsonValue m_objects = JsonValue::MakeArray();
            SceneWriteReport* m_report = nullptr;
            bool m_isPrefabFile = false;          ///< プレハブのファイルを書くか（置いた物の形にせず、展開して書く）
            const GameObject* m_prefabRoot = nullptr; ///< プレハブのファイルの根（親を null と書く）
            std::size_t m_expandedInstanceCount = 0;  ///< プレハブのファイルの中で展開した、置いた物の数（入れ子。Warn 1 つ）
            std::vector<std::string> m_missingPrefabs; ///< 読めずに差分を書かなかったプレハブ（Warn 1 つ）
            bool m_expandsInstances = false;           ///< 置いた物を、置いた物の形にせず普通の物として書くか（「プレハブを外す」。エンジン化の E3）
        };

        /// @brief 欄 1 つの差分を足す。
        void AddOverride(JsonValue& overrides, ObjectId prefabId, std::string_view component, std::string_view field, JsonValue value) {
            JsonValue entry = JsonValue::MakeObject();
            entry.Set(kObjectKey, JsonValue(FormatObjectId(prefabId)));
            entry.Set(kComponentKey, JsonValue(component));
            entry.Set(kFieldKey, JsonValue(field));
            entry.Set(kValueKey, std::move(value));
            overrides.Add(std::move(entry));
        }

        /// @brief 欄の表 fields で、物の値とプレハブの値（prefabFields。ファイルの形）を比べ、違う欄を差分に足す（GameObject と Transform の表）。
        void AddTableOverrides(JsonValue& overrides, ObjectId prefabId, std::string_view component, const FieldList& fields, const void* object, const JsonValue* prefabFields) {
            for (const FieldInfo& field : fields.m_fields) {
                if (!field.m_isSaved) {
                    continue;
                }
                JsonValue current = ToFileFieldValue(field, field.GetValue(object));
                const JsonValue* prefab = prefabFields != nullptr ? FindFieldValue(field, *prefabFields) : nullptr;
                if (prefab == nullptr || !(current == *prefab)) {
                    AddOverride(overrides, prefabId, component, field.m_name, std::move(current));
                }
            }
        }

        /// @brief 置いた物の中の物 1 つ（object。プレハブの中の ID は prefabId、プレハブの JSON は prefabObject）の、プレハブの値との差分を足す。
        void AddObjectOverrides(JsonValue& overrides, const GameObject& object, ObjectId prefabId, const JsonValue& prefabObject, bool isRoot, PrefabReferences& compare,
            OverrideReferences& write, SceneFieldReferences& references) {
            // 根の名前と有効と Transform は、置いた物の値をいつも書くので、差分にしない
            if (!isRoot) {
                AddTableOverrides(overrides, prefabId, kGameObjectComponentKey, GetGameObjectFields(), &object, &prefabObject);
                AddTableOverrides(overrides, prefabId, kTransformComponentKey, GetTransformFields(), &object.GetTransform(), prefabObject.Find(kTransformKey));
            }
            std::unordered_map<std::string, std::size_t> typeCounts;
            const JsonValue* components = prefabObject.Find(kComponentsKey);
            for (std::size_t i = 0; components != nullptr && components->IsArray() && i < components->GetSize(); ++i) {
                const JsonValue& prefabComponent = *components->At(i);
                const std::string typeName(prefabComponent.GetMemberString(kTypeKey));
                const std::size_t index = typeCounts[typeName]++;
                const Component* component = FindNthComponent(object, typeName, index);
                if (component == nullptr) {
                    continue; // 置いた物から消した Component は、最初の版では書かない
                }
                const std::string key = MakeComponentKey(typeName, index);
                const JsonValue* prefabEnabled = prefabComponent.Find(kEnabledKey);
                if (prefabEnabled == nullptr || !prefabEnabled->IsBool() || prefabEnabled->GetBool() != component->IsEnabled()) {
                    AddOverride(overrides, prefabId, key, kEnabledKey, JsonValue(component->IsEnabled()));
                }
                const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component->GetTypeId());
                const JsonValue* prefabFields = prefabComponent.Find(kFieldsKey);
                if (registration == nullptr || registration->m_fields == nullptr) {
                    continue;
                }
                const void* target = registration->m_toConstObject(*component);
                references.SetCurrentOwner(std::format("{} / {}", DescribeObject(object), typeName));
                for (const FieldInfo& field : registration->m_fields->m_fields) {
                    if (!field.m_isSaved) {
                        continue;
                    }
                    const JsonValue current = ToFileFieldValue(field, field.GetValue(target, &compare));
                    const JsonValue* prefab = prefabFields != nullptr ? FindFieldValue(field, *prefabFields) : nullptr;
                    if (prefab != nullptr && current == *prefab) {
                        continue;
                    }
                    write.SetCurrentField(field.m_name);
                    AddOverride(overrides, prefabId, key, field.m_name, ToFileFieldValue(field, field.GetValue(target, &write)));
                }
            }
        }

        void AppendObject(WriteContext& context, const GameObject& object);

        /// @brief プレハブを置いた物を、置いた物の形（ID、プレハブのパス、名前と有効、親、Transform、差分）で書く（子は書かない）。
        void AppendPrefabInstance(WriteContext& context, const GameObject& root, const PrefabInstance& instance) {
            JsonValue entry = JsonValue::MakeObject();
            entry.Set(kIdKey, JsonValue(FormatObjectId(root.GetId())));
            entry.Set(kPrefabKey, JsonValue(instance.GetPrefabPath()));
            const JsonValue objectFields = WriteFieldsToJson(GetGameObjectFields(), &root);
            if (const JsonObject* members = objectFields.FindObject()) {
                for (const JsonMember& member : *members) {
                    entry.Set(member.m_key, member.m_value);
                }
            }
            const Transform* parent = root.GetTransform().FindParent();
            entry.Set(kParentKey, parent != nullptr ? JsonValue(FormatObjectId(parent->GetGameObject().GetId())) : JsonValue(nullptr));
            entry.Set(kTransformKey, WriteFieldsToJson(GetTransformFields(), &root.GetTransform()));
            JsonValue overrides = JsonValue::MakeArray();
            const std::optional<std::filesystem::path> path = TryUtf8ToPath(instance.GetPrefabPath());
            const std::shared_ptr<const PrefabAsset> asset = path ? context.m_scene->GetServices().GetPrefabs().Load(*path) : nullptr;
            if (asset == nullptr) {
                context.m_missingPrefabs.push_back(instance.GetPrefabPath());
            }
            else {
                PrefabReferences compare(*context.m_scene, &context.m_scene->GetServices().GetAssetManager(), *asset, instance.GetEntries());
                OverrideReferences write(*context.m_references, *asset);
                const JsonValue* objects = asset->m_json.Find(kDataKey)->Find(kObjectsKey);
                for (std::size_t i = 0; i < objects->GetSize(); ++i) {
                    const JsonValue& prefabObject = *objects->At(i);
                    const JsonValue* idJson = prefabObject.Find(kIdKey);
                    const std::optional<ObjectId> prefabId = idJson != nullptr && idJson->IsString() ? ParseObjectId(idJson->GetString()) : std::nullopt;
                    const GameObject* object = prefabId ? context.m_scene->Resolve(instance.FindObject(*prefabId)) : nullptr;
                    if (object == nullptr) {
                        continue; // 置いた物から消した物は、最初の版では書かない
                    }
                    const JsonValue* parentJson = prefabObject.Find(kParentKey);
                    AddObjectOverrides(overrides, *object, *prefabId, prefabObject, parentJson == nullptr || parentJson->IsNull(), compare, write, *context.m_references);
                }
            }
            entry.Set(kOverridesKey, std::move(overrides));
            context.m_objects.Add(std::move(entry));
            ++context.m_report->m_objectCount;
        }

        /// @brief 物 1 つと、その子孫を、親が先の順に書く（破棄の予約が済んだ物とその子孫、生成待ちの物は書かない。置いた物は置いた物の形で書く）。
        void AppendObject(WriteContext& context, const GameObject& object) {
            if (object.IsPendingDestroy() || !context.m_listed.contains(&object)) {
                return;
            }
            if (!context.m_isPrefabFile && !context.m_expandsInstances) {
                if (const PrefabInstance* instance = object.FindComponent<PrefabInstance>()) {
                    AppendPrefabInstance(context, object, *instance);
                    return;
                }
            }
            JsonValue entry = JsonValue::MakeObject();
            entry.Set(kIdKey, JsonValue(FormatObjectId(object.GetId())));
            // 名前と有効（GameObject の欄の表。物の JSON の頭に並べる）
            const JsonValue objectFields = WriteFieldsToJson(GetGameObjectFields(), &object);
            if (const JsonObject* members = objectFields.FindObject()) {
                for (const JsonMember& member : *members) {
                    entry.Set(member.m_key, member.m_value);
                }
            }
            const Transform* parent = &object == context.m_prefabRoot ? nullptr : object.GetTransform().FindParent();
            entry.Set(kParentKey, parent != nullptr ? JsonValue(FormatObjectId(parent->GetGameObject().GetId())) : JsonValue(nullptr));
            entry.Set(kTransformKey, WriteFieldsToJson(GetTransformFields(), &object.GetTransform()));
            JsonValue components = JsonValue::MakeArray();
            for (const Component* component : object.GetComponents()) {
                if (component->IsPendingDestroy()) {
                    continue;
                }
                // プレハブのファイルの中の置いた物は、印を書かずに展開する（入れ子にしない。細部 2）
                if (component->GetTypeId() == ComponentTypeId::Get<PrefabInstance>()) {
                    if (!context.m_expandsInstances) {
                        ++context.m_expandedInstanceCount;
                    }
                    continue;
                }
                JsonValue componentJson;
                if (TryWriteComponent(*component, *context.m_references, componentJson)) {
                    components.Add(std::move(componentJson));
                    ++context.m_report->m_componentCount;
                }
                else {
                    context.m_report->m_skipped.push_back(std::format("{}: component type {} is not registered (ENGINE_REGISTER_COMPONENT)", DescribeObject(object),
                        component->GetTypeId().GetName()));
                }
            }
            entry.Set(kComponentsKey, std::move(components));
            context.m_objects.Add(std::move(entry));
            ++context.m_report->m_objectCount;
            for (const Transform* child : object.GetTransform().GetChildren()) {
                AppendObject(context, child->GetGameObject());
            }
        }

        /// @brief 書いた後の Warn（登録の無い型、書けなかった資産、無い物、読めないプレハブ、展開した入れ子）と、Scene の中の Material の列。
        [[nodiscard]] JsonValue FinishWrite(WriteContext& context, std::string_view fileKind) {
            SceneWriteReport& report = *context.m_report;
            SceneFieldReferences& references = *context.m_references;
            // Scene の中の Material（物の欄が "#m<番号>" で指した物。番号の順に書く。Material の欄は Material を指さないので、書く間に表は増えない。エンジン化の E2 ③）
            JsonValue materialsJson = JsonValue::MakeArray();
            for (std::size_t i = 0; i < references.GetSceneMaterials().size(); ++i) {
                const std::shared_ptr<Material> material = references.GetSceneMaterials()[i];
                const std::string id = SceneFieldReferences::FormatSceneMaterialReference(i);
                references.SetCurrentOwner(std::format("material {}", id));
                JsonValue entry = JsonValue::MakeObject();
                entry.Set(kIdKey, JsonValue(id));
                entry.Set(kFieldsKey, WriteMaterialFields(*material, &references));
                materialsJson.Add(std::move(entry));
            }
            if (!report.m_skipped.empty()) {
                ENGINE_LOG_WARN(std::format("{}: {} component(s) are not written because their types are not registered (first: {}).", fileKind, report.m_skipped.size(),
                    report.m_skipped.front()));
            }
            report.m_unwrittenAssetCount = references.GetUnwrittenAssetCount();
            report.m_unwrittenAssets = references.GetUnwrittenAssets();
            report.m_missingObjectCount = references.GetMissingObjectCount();
            if (report.m_unwrittenAssetCount > 0) {
                // どの物・型・欄かを 1 つの Warn に並べる（多いときは頭の 8 件）
                constexpr std::size_t kMaxListedAssets = 8;
                std::string list;
                for (std::size_t i = 0; i < std::min(kMaxListedAssets, report.m_unwrittenAssets.size()); ++i) {
                    list += (i == 0 ? "" : "; ") + report.m_unwrittenAssets[i];
                }
                if (report.m_unwrittenAssets.size() > kMaxListedAssets) {
                    list += "; ...";
                }
                ENGINE_LOG_WARN(std::format("{}: {} asset reference(s) are written as null because assets made by code cannot be saved: {}", fileKind, report.m_unwrittenAssetCount, list));
            }
            if (report.m_missingObjectCount > 0) {
                ENGINE_LOG_WARN(std::format("{}: {} object reference(s) are written as null because the objects are not in the scene.", fileKind, report.m_missingObjectCount));
            }
            if (!context.m_missingPrefabs.empty()) {
                ENGINE_LOG_WARN(std::format("{}: {} placed prefab(s) are written without their changes because the prefab cannot be read (first: {}).", fileKind,
                    context.m_missingPrefabs.size(), context.m_missingPrefabs.front()));
            }
            if (context.m_expandedInstanceCount > 0) {
                ENGINE_LOG_WARN(std::format("{}: {} placed prefab(s) inside the prefab are written as plain objects (prefabs are not nested).", fileKind, context.m_expandedInstanceCount));
            }
            return materialsJson;
        }

        /// @brief 物 1 つの、読んだ途中の値。
        struct PendingObject final {
            GameObject* m_object = nullptr;
            const JsonValue* m_placement = nullptr;  ///< 親と Transform を読む JSON（プレハブの中の子は作るときに入れたので nullptr）
            const JsonValue* m_components = nullptr; ///< Component の列の JSON（無ければ nullptr）
            IFieldReferenceResolver* m_resolver = nullptr; ///< 欄を入れる口（nullptr は Scene の口。プレハブの中の物はプレハブの口）
        };

        /// @brief 足した Component と、後で入れる欄。
        struct PendingComponent final {
            Component* m_component = nullptr;
            const JsonValue* m_fields = nullptr;
            IFieldReferenceResolver* m_resolver = nullptr; ///< nullptr は Scene の口
        };

        /// @brief 置いた物の、後で当てる差分。
        struct PendingOverrides final {
            GameObject* m_root = nullptr;
            std::shared_ptr<const PrefabAsset> m_asset;
            const JsonValue* m_overrides = nullptr;
        };

        /// @brief 物を読む間の値（Scene のファイル、プレハブの編集の場面、Instantiate で共有する）。
        struct ReadContext final {
            Scene* m_scene = nullptr;
            SceneReadReport* m_report = nullptr;
            std::unordered_map<ObjectId, GameObject*> m_objectsByFileId; ///< ファイルの中の ID（置いた物の子は、置いた物の ID から作った ID）の表
            std::vector<PendingObject> m_objects;
            std::vector<PendingComponent> m_components;
            std::vector<PendingOverrides> m_overrides;
            std::vector<std::unique_ptr<IFieldReferenceResolver>> m_ownedResolvers; ///< プレハブの口（読み終えるまで持つ）
            bool m_keepsFileIds = true; ///< ファイルの ID を物に入れるか（false: 新しい ID のまま、表にだけ入れる。物の木の複製。エンジン化の E3）
        };

        /// @brief 名前と有効だけの JSON（GameObject の欄の表に渡す。ほかの鍵を渡すと知らない欄の Warn になる）。
        [[nodiscard]] JsonValue MakeObjectFieldsJson(const JsonValue& entry) {
            JsonValue objectFields = JsonValue::MakeObject();
            for (const std::string_view key : { std::string_view("name"), std::string_view("active") }) {
                if (const JsonValue* value = entry.Find(key)) {
                    objectFields.Set(key, *value);
                }
            }
            return objectFields;
        }

        /// @brief 物にファイルの ID を入れ、ID の表に入れる（無い・重なる ID は Warn で、新しい ID のまま）。
        void AssignFileId(ReadContext& context, GameObject& object, std::optional<ObjectId> fileId, std::string_view where) {
            SceneReadReport& report = *context.m_report;
            if (!fileId) {
                AddWarning(report, std::format("Scene file: {} has no valid id (16 hex digits); a new id {} is used.", where, FormatObjectId(object.GetId())));
            }
            else if (context.m_objectsByFileId.contains(*fileId)) {
                AddWarning(report, std::format("Scene file: {} repeats the id {}; a new id {} is used and others cannot refer to it.", where, FormatObjectId(*fileId),
                    FormatObjectId(object.GetId())));
            }
            else if (!context.m_keepsFileIds) {
                context.m_objectsByFileId.emplace(*fileId, &object);
            }
            else {
                context.m_objectsByFileId.emplace(*fileId, &object);
                if (!context.m_scene->TrySetObjectId(object, *fileId)) {
                    AddWarning(report, std::format("Scene file: the id {} of {} is already used in the scene; a new id {} is used.", FormatObjectId(*fileId), where,
                        FormatObjectId(object.GetId())));
                }
            }
        }

        /// @brief プレハブの物を作る（根と子孫。子の親と Transform と名前と有効は、ここで入れる。根の親と Transform は呼ぶ側）。
        /// @param instanceId 置いた物の ID（ファイルの置いた物の ID。無ければ根の新しい ID を使い、ID の表に入れない）
        /// @param rootFields 根の名前と有効を読む JSON（ファイルの置いた物の物か、プレハブの根）
        /// @param rootPlacement 根の親と Transform を読む JSON（nullptr なら呼ぶ側が入れる）
        /// @return 根の物（形が違えば nullptr）
        GameObject* CreatePrefabObjects(ReadContext& context, const std::shared_ptr<const PrefabAsset>& asset, std::optional<ObjectId> instanceId, const JsonValue& rootFields,
            const JsonValue* rootPlacement) {
            Scene& scene = *context.m_scene;
            const JsonValue* objects = asset->m_json.Find(kDataKey)->Find(kObjectsKey);
            // 根（親の無い物。PrefabLibrary が 1 つだけと確かめてある）
            const JsonValue* rootJson = nullptr;
            for (std::size_t i = 0; i < objects->GetSize() && rootJson == nullptr; ++i) {
                const JsonValue* parent = objects->At(i)->Find(kParentKey);
                rootJson = parent == nullptr || parent->IsNull() ? objects->At(i) : nullptr;
            }
            const JsonValue* rootIdJson = rootJson != nullptr ? rootJson->Find(kIdKey) : nullptr;
            const std::optional<ObjectId> rootPrefabId = rootIdJson != nullptr && rootIdJson->IsString() ? ParseObjectId(rootIdJson->GetString()) : std::nullopt;
            if (!rootPrefabId) {
                AddWarning(*context.m_report, std::format("Prefab {}: the root object has no valid id; it is not placed.", asset->m_path));
                return nullptr;
            }
            GameObject& root = scene.CreateObject(std::string(rootFields.GetMemberString("name", kDefaultObjectName)));
            ++context.m_report->m_objectCount;
            if (instanceId) {
                AssignFileId(context, root, instanceId, std::format("the placed prefab {}", asset->m_path));
            }
            const ObjectId baseId = instanceId.value_or(root.GetId());
            AppendFieldWarnings(*context.m_report, ReadFieldsFromJson(GetGameObjectFields(), &root, MakeObjectFieldsJson(rootFields), DescribeObject(root)));
            std::vector<PrefabInstance::Entry> entries;
            entries.push_back({ *rootPrefabId, root.GetHandle() });
            std::unordered_map<ObjectId, GameObject*> byPrefabId;
            byPrefabId.emplace(*rootPrefabId, &root);
            // 子（ID は置いた物の ID とプレハブの中の ID から作る。読み直しても同じ）
            std::vector<std::pair<const JsonValue*, GameObject*>> children;
            for (std::size_t i = 0; i < objects->GetSize(); ++i) {
                const JsonValue& entry = *objects->At(i);
                if (&entry == rootJson) {
                    continue;
                }
                const JsonValue* idJson = entry.Find(kIdKey);
                const std::optional<ObjectId> prefabId = idJson != nullptr && idJson->IsString() ? ParseObjectId(idJson->GetString()) : std::nullopt;
                if (!prefabId || byPrefabId.contains(*prefabId)) {
                    AddWarning(*context.m_report, std::format("Prefab {}: objects[{}] has no valid or unique id; it is skipped.", asset->m_path, i));
                    continue;
                }
                GameObject& child = scene.CreateObject(std::string(entry.GetMemberString("name", kDefaultObjectName)));
                ++context.m_report->m_objectCount;
                const ObjectId childId = PrefabInstance::MakeInstanceObjectId(baseId, *prefabId);
                if (instanceId) {
                    AssignFileId(context, child, childId, std::format("an object of the placed prefab {}", asset->m_path));
                }
                else {
                    static_cast<void>(scene.TrySetObjectId(child, childId)); // 重なれば新しい ID のまま
                }
                AppendFieldWarnings(*context.m_report, ReadFieldsFromJson(GetGameObjectFields(), &child, MakeObjectFieldsJson(entry), DescribeObject(child)));
                entries.push_back({ *prefabId, child.GetHandle() });
                byPrefabId.emplace(*prefabId, &child);
                children.emplace_back(&entry, &child);
            }
            // 子の親と Transform（ファイルの順に付けるので、兄弟の順はファイルの順）
            for (const auto& [entry, child] : children) {
                const JsonValue* parentJson = entry->Find(kParentKey);
                const std::optional<ObjectId> parentId = parentJson != nullptr && parentJson->IsString() ? ParseObjectId(parentJson->GetString()) : std::nullopt;
                const auto parent = parentId ? byPrefabId.find(*parentId) : byPrefabId.end();
                child->GetTransform().SetParent(parent != byPrefabId.end() && parent->second != child ? &parent->second->GetTransform() : &root.GetTransform(), false);
                if (const JsonValue* transformJson = entry->Find(kTransformKey)) {
                    AppendFieldWarnings(*context.m_report, ReadFieldsFromJson(GetTransformFields(), &child->GetTransform(), *transformJson, DescribeObject(*child) + " transform"));
                }
            }
            // 印（根の最初の Component。欄はパスだけ）と、プレハブの値を入れる口
            PrefabInstance& instance = root.AddComponent<PrefabInstance>();
            instance.SetPrefabPath(asset->m_path);
            instance.SetEntries(entries);
            auto resolver = std::make_unique<PrefabReferences>(scene, &scene.GetServices().GetAssetManager(), *asset, std::move(entries));
            IFieldReferenceResolver* prefabResolver = resolver.get();
            context.m_ownedResolvers.push_back(std::move(resolver));
            context.m_objects.push_back({ &root, rootPlacement, rootJson->Find(kComponentsKey), prefabResolver });
            for (const auto& [entry, child] : children) {
                context.m_objects.push_back({ child, nullptr, entry->Find(kComponentsKey), prefabResolver });
            }
            return &root;
        }

        /// @brief 物を作る段（① の物の作り）。置いた物はプレハブから作り、差分は ④ に回す。
        void CreateObjects(ReadContext& context, const JsonValue& objects, bool allowsPrefabs) {
            Scene& scene = *context.m_scene;
            SceneReadReport& report = *context.m_report;
            for (std::size_t index = 0; index < objects.GetSize(); ++index) {
                const JsonValue& entry = *objects.At(index);
                if (!entry.IsObject()) {
                    AddWarning(report, std::format("Scene file: objects[{}] is not an object; it is skipped.", index));
                    continue;
                }
                const JsonValue* idJson = entry.Find(kIdKey);
                const std::optional<ObjectId> fileId = idJson != nullptr && idJson->IsString() ? ParseObjectId(idJson->GetString()) : std::nullopt;
                // 置いた物（エンジン化の E2 ⑥）
                if (const JsonValue* prefab = entry.Find(kPrefabKey); allowsPrefabs && prefab != nullptr) {
                    const std::optional<std::filesystem::path> path = prefab->IsString() ? TryUtf8ToPath(prefab->GetString()) : std::nullopt;
                    std::shared_ptr<const PrefabAsset> asset = path ? scene.GetServices().GetPrefabs().Load(*path) : nullptr;
                    if (asset != nullptr) {
                        const bool keepsIds = context.m_keepsFileIds;
                        GameObject* root = CreatePrefabObjects(context, asset, keepsIds && fileId ? fileId : std::optional<ObjectId>(), entry, &entry);
                        if (root != nullptr && !keepsIds && fileId && !context.m_objectsByFileId.contains(*fileId)) {
                            // 複製（エンジン化の E3）: 物は新しい ID（子は新しい根の ID から作った ID）。木の中の欄が指すファイルの ID を、作った物に引けるようにする
                            context.m_objectsByFileId.emplace(*fileId, root);
                            if (const PrefabInstance* instance = root->FindComponent<PrefabInstance>()) {
                                for (const PrefabInstance::Entry& placed : instance->GetEntries()) {
                                    if (GameObject* object = scene.Resolve(placed.m_object); object != nullptr && object != root) {
                                        context.m_objectsByFileId.emplace(PrefabInstance::MakeInstanceObjectId(*fileId, placed.m_prefabId), object);
                                    }
                                }
                            }
                        }
                        if (root != nullptr) {
                            if (const JsonValue* overrides = entry.Find(kOverridesKey); overrides != nullptr && overrides->IsArray()) {
                                context.m_overrides.push_back({ root, std::move(asset), overrides });
                            }
                            continue;
                        }
                    }
                    AddWarning(report, std::format("Scene file: the prefab of objects[{}] ({}) cannot be read; an empty object is placed instead.", index,
                        prefab->IsString() ? prefab->GetString() : std::string_view("?")));
                    // 読めないプレハブは、名前と Transform だけの物にする（保存し直すと、置いた物の形は失われる）
                }
                GameObject& object = scene.CreateObject(std::string(entry.GetMemberString("name", kDefaultObjectName)));
                ++report.m_objectCount;
                AssignFileId(context, object, fileId, std::format("objects[{}]", index));
                AppendFieldWarnings(report, ReadFieldsFromJson(GetGameObjectFields(), &object, MakeObjectFieldsJson(entry), DescribeObject(object)));
                context.m_objects.push_back({ &object, &entry, entry.Find(kPrefabKey) != nullptr ? nullptr : entry.Find(kComponentsKey), nullptr });
            }
        }

        /// @brief 親と Transform を入れる段（ファイルの順に付けるので、兄弟の順はファイルの順。Transform は親を付けた後に、親からの値を入れる）。
        void PlaceObjects(ReadContext& context) {
            for (const PendingObject& pending : context.m_objects) {
                if (pending.m_placement == nullptr) {
                    continue;
                }
                const JsonValue* parentJson = pending.m_placement->Find(kParentKey);
                if (parentJson != nullptr && !parentJson->IsNull()) {
                    const std::optional<ObjectId> parentId = parentJson->IsString() ? ParseObjectId(parentJson->GetString()) : std::nullopt;
                    const auto parentIt = parentId ? context.m_objectsByFileId.find(*parentId) : context.m_objectsByFileId.end();
                    if (parentIt == context.m_objectsByFileId.end() || parentIt->second == pending.m_object) {
                        AddWarning(*context.m_report, std::format("Scene file: the parent of {} is not an object in the file; it is placed at the root.", DescribeObject(*pending.m_object)));
                    }
                    else {
                        pending.m_object->GetTransform().SetParent(&parentIt->second->GetTransform(), false);
                    }
                }
                if (const JsonValue* transformJson = pending.m_placement->Find(kTransformKey)) {
                    AppendFieldWarnings(*context.m_report,
                        ReadFieldsFromJson(GetTransformFields(), &pending.m_object->GetTransform(), *transformJson, DescribeObject(*pending.m_object) + " transform"));
                }
            }
        }

        /// @brief Component を名前から足す段（② その場で OnAwake）と有効。
        void AddComponents(ReadContext& context) {
            SceneReadReport& report = *context.m_report;
            for (const PendingObject& pending : context.m_objects) {
                const JsonValue* components = pending.m_components;
                if (components == nullptr) {
                    continue;
                }
                if (!components->IsArray()) {
                    AddWarning(report, std::format("Scene file: the components of {} are not an array; they are skipped.", DescribeObject(*pending.m_object)));
                    continue;
                }
                std::unordered_map<std::string, std::size_t> typeCounts; // 物の中の、型ごとのファイルの Component の数
                for (std::size_t index = 0; index < components->GetSize(); ++index) {
                    const JsonValue& componentJson = *components->At(index);
                    const std::string_view typeName = componentJson.GetMemberString(kTypeKey);
                    if (!componentJson.IsObject() || typeName.empty()) {
                        AddWarning(report, std::format("Scene file: component {} of {} has no type; it is skipped.", index, DescribeObject(*pending.m_object)));
                        continue;
                    }
                    Component* component = nullptr;
                    const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(typeName);
                    if (registration != nullptr) {
                        // 前の Component の OnAwake が足した同じ型の物（ScreenFade の UiImage など）があれば、足さずにそれに入れる（同じ型の何番目かで合わせる。
                        // 足すと 2 つになり、保存し直すたびに増える。エンジン化の E2 ⑧ の試しで見つけた）
                        const std::size_t sameTypeIndex = typeCounts[std::string(typeName)]++;
                        component = const_cast<Component*>(FindNthComponent(*pending.m_object, typeName, sameTypeIndex));
                        if (component == nullptr) {
                            component = &registration->m_addTo(*pending.m_object);
                        }
                        context.m_components.push_back({ component, componentJson.Find(kFieldsKey), pending.m_resolver });
                    }
                    else {
                        // 登録の無い型は、JSON を持つ置き場にする（保存し直しても元の JSON を書き戻す）
                        component = &pending.m_object->AddComponent<MissingComponent>(std::string(typeName), componentJson);
                        ++report.m_missingComponentCount;
                        AddWarning(report, std::format("Scene file: component type {} of {} is not registered; its values are kept as a missing component.", typeName,
                            DescribeObject(*pending.m_object)));
                    }
                    ++report.m_componentCount;
                    if (const JsonValue* enabled = componentJson.Find(kEnabledKey)) {
                        if (enabled->IsBool()) {
                            component->SetEnabled(enabled->GetBool());
                        }
                        else {
                            AddWarning(report, std::format("Scene file: \"enabled\" of component {} of {} is not a bool; it is ignored.", typeName, DescribeObject(*pending.m_object)));
                        }
                    }
                }
            }
        }

        /// @brief 全部の Component の欄を入れる段（③ 物の参照はどの順でも ① の ID の表で引ける）。
        void ReadComponentFieldValues(ReadContext& context, IFieldReferenceResolver* sceneReferences) {
            for (const PendingComponent& pending : context.m_components) {
                if (pending.m_fields != nullptr) {
                    AppendFieldWarnings(*context.m_report, ReadComponentFields(*pending.m_component, *pending.m_fields, pending.m_resolver != nullptr ? pending.m_resolver : sceneReferences));
                }
            }
        }

        /// @brief 置いた物の差分を当てる段（④ プレハブの値の後に入れる）。
        void ApplyOverrides(ReadContext& context, IFieldReferenceResolver& sceneReferences) {
            SceneReadReport& report = *context.m_report;
            for (const PendingOverrides& pending : context.m_overrides) {
                const PrefabInstance* instance = pending.m_root->FindComponent<PrefabInstance>();
                OverrideReferences references(sceneReferences, *pending.m_asset);
                for (std::size_t i = 0; i < pending.m_overrides->GetSize(); ++i) {
                    const JsonValue& entry = *pending.m_overrides->At(i);
                    const JsonValue* idJson = entry.Find(kObjectKey);
                    const std::optional<ObjectId> prefabId = idJson != nullptr && idJson->IsString() ? ParseObjectId(idJson->GetString()) : std::nullopt;
                    GameObject* object = prefabId && instance != nullptr ? context.m_scene->Resolve(instance->FindObject(*prefabId)) : nullptr;
                    const std::string_view componentKey = entry.GetMemberString(kComponentKey);
                    const std::string_view fieldName = entry.GetMemberString(kFieldKey);
                    const JsonValue* value = entry.Find(kValueKey);
                    if (object == nullptr || fieldName.empty() || value == nullptr) {
                        AddWarning(report, std::format("Scene file: override {} of the placed prefab {} does not match the prefab; it is ignored.", i, pending.m_asset->m_path));
                        continue;
                    }
                    JsonValue fields = JsonValue::MakeObject();
                    fields.Set(fieldName, *value);
                    if (componentKey == kGameObjectComponentKey) {
                        AppendFieldWarnings(report, ReadFieldsFromJson(GetGameObjectFields(), object, fields, DescribeObject(*object), &references));
                        continue;
                    }
                    if (componentKey == kTransformComponentKey) {
                        AppendFieldWarnings(report, ReadFieldsFromJson(GetTransformFields(), &object->GetTransform(), fields, DescribeObject(*object) + " transform", &references));
                        continue;
                    }
                    const std::size_t hash = componentKey.rfind('#');
                    std::size_t index = 0;
                    const std::string_view number = hash != std::string_view::npos ? componentKey.substr(hash + 1) : std::string_view();
                    const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), index);
                    Component* component = hash != std::string_view::npos && error == std::errc{} && end == number.data() + number.size()
                        ? const_cast<Component*>(FindNthComponent(*object, componentKey.substr(0, hash), index))
                        : nullptr;
                    if (component == nullptr) {
                        AddWarning(report, std::format("Scene file: override {} of the placed prefab {} names the component {} that is not there; it is ignored.", i,
                            pending.m_asset->m_path, componentKey));
                        continue;
                    }
                    if (fieldName == kEnabledKey) {
                        if (value->IsBool()) {
                            component->SetEnabled(value->GetBool());
                        }
                        continue;
                    }
                    AppendFieldWarnings(report, ReadComponentFields(*component, fields, &references));
                }
            }
        }

        /// @brief 包みを確かめる（形式の名前、版、"data"）。
        /// @return "data"（違えば Error を出して nullptr）
        [[nodiscard]] const JsonValue* CheckEnvelope(const JsonValue& json, std::string_view format, int maxVersion, std::string_view fileKind) {
            if (!json.IsObject()) {
                ENGINE_LOG_ERROR(std::format("{}: the root is not an object.", fileKind));
                return nullptr;
            }
            if (json.GetMemberString(kFormatKey) != format) {
                ENGINE_LOG_ERROR(std::format("{}: the format is \"{}\", not \"{}\".", fileKind, json.GetMemberString(kFormatKey), format));
                return nullptr;
            }
            const JsonValue* version = json.Find(kVersionKey);
            if (version == nullptr || !version->IsNumber() || version->GetNumber() != static_cast<double>(version->GetInt()) || version->GetInt() < 1) {
                ENGINE_LOG_ERROR(std::format("{}: the version must be an integer of 1 or more.", fileKind));
                return nullptr;
            }
            if (version->GetInt() > maxVersion) {
                ENGINE_LOG_ERROR(std::format("{}: the version {} is newer than this build reads ({}).", fileKind, version->GetInt(), maxVersion));
                return nullptr;
            }
            const JsonValue* data = json.Find(kDataKey);
            if (data == nullptr || !data->IsObject()) {
                ENGINE_LOG_ERROR(std::format("{}: \"data\" is not an object.", fileKind));
                return nullptr;
            }
            return data;
        }

        /// @brief Scene のファイルとプレハブのファイルの "data" を読む（① 物 → 親と Transform → ② Component → Material → ③ 欄 → ④ 差分）。
        void ReadData(Scene& scene, const JsonValue& data, SceneReadReport& report, bool allowsPrefabs) {
            if (const JsonValue* settings = data.Find(kSettingsKey)) {
                ReadSettings(scene, *settings, report);
            }
            const JsonValue* objects = data.Find(kObjectsKey);
            if (objects == nullptr) {
                return;
            }
            if (!objects->IsArray()) {
                AddWarning(report, "Scene file: \"objects\" is not an array; no objects are read.");
                return;
            }
            ReadContext context;
            context.m_scene = &scene;
            context.m_report = &report;
            CreateObjects(context, *objects, allowsPrefabs);
            PlaceObjects(context);
            AddComponents(context);
            // ③ 物の参照はファイルの中の ID の表で引く。資産は AssetManager から読む（エンジン化の E2 ②）。Scene の中の Material を先に作る（E2 ③）
            SceneFieldReferences references(scene, &scene.GetServices().GetAssetManager());
            references.SetFileObjects(&context.m_objectsByFileId);
            if (const JsonValue* materials = data.Find(kMaterialsKey)) {
                references.SetSceneMaterials(ReadSceneMaterials(*materials, references, report));
            }
            ReadComponentFieldValues(context, &references);
            ApplyOverrides(context, references);
        }

        /// @brief Component が入っている置いた物と、その中の ID（無ければ空）。
        struct PrefabLookup final {
            const PrefabInstance* m_instance = nullptr;
            std::shared_ptr<const PrefabAsset> m_asset;
            const JsonValue* m_prefabComponent = nullptr; ///< プレハブの中の同じ Component の JSON
        };

        /// @brief Component の物を含む置いた物を探し、プレハブの中の同じ Component の JSON を引く。
        [[nodiscard]] std::optional<PrefabLookup> FindPrefabLookup(const Component& component) {
            const GameObject& object = component.GetGameObject();
            for (const Transform* transform = &object.GetTransform(); transform != nullptr; transform = transform->FindParent()) {
                const PrefabInstance* instance = transform->GetGameObject().FindComponent<PrefabInstance>();
                if (instance == nullptr) {
                    continue;
                }
                const ObjectId prefabId = instance->FindPrefabId(object.GetHandle());
                if (!prefabId.IsValid()) {
                    return std::nullopt; // 置いた物に足した物（最初の版ではプレハブと比べない）
                }
                const std::optional<std::filesystem::path> path = TryUtf8ToPath(instance->GetPrefabPath());
                std::shared_ptr<const PrefabAsset> asset = path ? component.GetScene().GetServices().GetPrefabs().Load(*path) : nullptr;
                const JsonValue* prefabObject = asset != nullptr ? FindPrefabObject(*asset, prefabId) : nullptr;
                if (prefabObject == nullptr) {
                    return std::nullopt;
                }
                const JsonValue* prefabComponent = FindPrefabComponent(*prefabObject, component.GetTypeId().GetName(), FindComponentIndex(component));
                if (prefabComponent == nullptr) {
                    return std::nullopt;
                }
                return PrefabLookup{ instance, std::move(asset), prefabComponent };
            }
            return std::nullopt;
        }
    } // namespace

    JsonValue WriteSceneJson(const Scene& scene, SceneWriteReport* outReport) {
        SceneWriteReport report;
        const std::vector<const GameObject*> objects = scene.GetObjects();
        // 資産と物の参照の口（エンジン化の E2 ②）
        SceneFieldReferences references(scene, &scene.GetServices().GetAssetManager());
        WriteContext context;
        context.m_scene = &scene;
        context.m_listed = std::unordered_set<const GameObject*>(objects.begin(), objects.end());
        context.m_references = &references;
        context.m_report = &report;
        // 根は、根の並び（階層の窓と同じ順）で書く
        for (const GameObject* object : scene.GetRootObjects()) {
            AppendObject(context, *object);
        }
        JsonValue materialsJson = FinishWrite(context, "Scene file");
        JsonValue data = JsonValue::MakeObject();
        data.Set(kSettingsKey, WriteSettings(scene));
        data.Set(kMaterialsKey, std::move(materialsJson));
        data.Set(kObjectsKey, std::move(context.m_objects));
        JsonValue file = JsonValue::MakeObject();
        file.Set(kFormatKey, JsonValue(kSceneFileFormat));
        file.Set(kVersionKey, JsonValue(kSceneFileVersion));
        file.Set(kDataKey, std::move(data));
        if (outReport != nullptr) {
            *outReport = std::move(report);
        }
        return file;
    }

    std::vector<AssetRequest> CollectSceneAssetRequests(const JsonValue& json) {
        std::vector<AssetRequest> requests;
        const JsonValue* data = json.Find(kDataKey);
        // Scene の中の Material のテクスチャ（エンジン化の E2 ③）
        const JsonValue* materials = data != nullptr ? data->Find(kMaterialsKey) : nullptr;
        for (std::size_t i = 0; materials != nullptr && materials->IsArray() && i < materials->GetSize(); ++i) {
            const JsonValue* fields = materials->At(i)->Find(kFieldsKey);
            for (const FieldInfo& field : GetMaterialFields().m_fields) {
                if (const JsonValue* value = fields != nullptr ? fields->Find(field.m_name) : nullptr) {
                    CollectFieldRequests(field, field.m_kind, *value, requests);
                }
            }
        }
        // 物の欄（置いた物はプレハブの中の値を読むので、ここでは差分の値だけ。プレハブの資産は置くときに読む）
        const JsonValue* objects = data != nullptr ? data->Find(kObjectsKey) : nullptr;
        for (std::size_t i = 0; objects != nullptr && objects->IsArray() && i < objects->GetSize(); ++i) {
            const JsonValue* components = objects->At(i)->Find(kComponentsKey);
            for (std::size_t c = 0; components != nullptr && components->IsArray() && c < components->GetSize(); ++c) {
                const JsonValue& component = *components->At(c);
                const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component.GetMemberString(kTypeKey));
                const JsonValue* fields = component.Find(kFieldsKey);
                if (registration == nullptr || registration->m_fields == nullptr || fields == nullptr) {
                    continue;
                }
                for (const FieldInfo& field : registration->m_fields->m_fields) {
                    if (const JsonValue* value = FindFieldValue(field, *fields)) {
                        CollectFieldRequests(field, field.m_kind, *value, requests);
                    }
                }
            }
        }
        return requests;
    }

    bool ReadSceneJson(Scene& scene, const JsonValue& json, SceneReadReport& outReport) {
        outReport = SceneReadReport{};
        const JsonValue* data = CheckEnvelope(json, kSceneFileFormat, kSceneFileVersion, "Scene file");
        if (data == nullptr) {
            return false;
        }
        // 版 1 より前の形は無い（版を進めたら、ここで前の版の data を今の形に読み替える）
        ReadData(scene, *data, outReport, true);
        return true;
    }

    JsonValue WriteObjectTreeJson(const GameObject& root, SceneWriteReport* outReport, bool expandsPrefabInstances) {
        SceneWriteReport report;
        const Scene& scene = root.GetScene();
        SceneFieldReferences references(scene, &scene.GetServices().GetAssetManager());
        WriteContext context;
        context.m_scene = &scene;
        context.m_references = &references;
        context.m_report = &report;
        context.m_expandsInstances = expandsPrefabInstances;
        // 書くのは root と子孫だけ（プレハブを置いた物は、置いた物の形）
        std::vector<const Transform*> stack{ &root.GetTransform() };
        while (!stack.empty()) {
            const Transform* transform = stack.back();
            stack.pop_back();
            context.m_listed.insert(&transform->GetGameObject());
            for (const Transform* child : transform->GetChildren()) {
                stack.push_back(child);
            }
        }
        AppendObject(context, root);
        JsonValue materialsJson = FinishWrite(context, "Object tree");
        JsonValue data = JsonValue::MakeObject();
        data.Set(kMaterialsKey, std::move(materialsJson));
        data.Set(kObjectsKey, std::move(context.m_objects));
        JsonValue file = JsonValue::MakeObject();
        file.Set(kFormatKey, JsonValue(kSceneFileFormat));
        file.Set(kVersionKey, JsonValue(kSceneFileVersion));
        file.Set(kDataKey, std::move(data));
        if (outReport != nullptr) {
            *outReport = std::move(report);
        }
        return file;
    }

    GameObject* ReadObjectTreeJson(Scene& scene, const JsonValue& json, const ObjectTreeReadOptions& options, SceneReadReport& outReport) {
        outReport = SceneReadReport{};
        const JsonValue* data = CheckEnvelope(json, kSceneFileFormat, kSceneFileVersion, "Object tree");
        const JsonValue* objectsJson = data != nullptr ? data->Find(kObjectsKey) : nullptr;
        if (objectsJson == nullptr || !objectsJson->IsArray() || objectsJson->GetSize() == 0 || !objectsJson->At(0)->IsObject()) {
            ENGINE_LOG_ERROR("failed: ReadObjectTreeJson: the object tree has no objects.");
            return nullptr;
        }
        // 根の親は、JSON の値でなく options で決める（根の Transform は親からの値。親を付ける前に入れても、付けた後の値は同じ）
        JsonValue objects = *objectsJson;
        JsonValue rootEntry = *objects.At(0);
        rootEntry.Set(kParentKey, JsonValue(nullptr));
        JsonValue rebuilt = JsonValue::MakeArray();
        rebuilt.Add(std::move(rootEntry));
        for (std::size_t i = 1; i < objects.GetSize(); ++i) {
            rebuilt.Add(*objects.At(i));
        }
        ReadContext context;
        context.m_scene = &scene;
        context.m_report = &outReport;
        context.m_keepsFileIds = options.m_keepsIds;
        CreateObjects(context, rebuilt, true);
        if (context.m_objects.empty()) {
            ENGINE_LOG_ERROR("failed: ReadObjectTreeJson: the root object could not be created.");
            return nullptr;
        }
        GameObject* const root = context.m_objects.front().m_object;
        PlaceObjects(context);
        AddComponents(context);
        SceneFieldReferences references(scene, &scene.GetServices().GetAssetManager());
        references.SetFileObjects(&context.m_objectsByFileId);
        references.SetFallsBackToScene(true);
        if (const JsonValue* materials = data->Find(kMaterialsKey)) {
            references.SetSceneMaterials(ReadSceneMaterials(*materials, references, outReport));
        }
        ReadComponentFieldValues(context, &references);
        ApplyOverrides(context, references);
        if (options.m_parent != nullptr) {
            root->GetTransform().SetParent(options.m_parent, false);
        }
        if (options.m_siblingIndex) {
            root->GetTransform().SetSiblingIndex(*options.m_siblingIndex); // 親が無ければ、根の並びの中の番号
        }
        return root;
    }

    JsonValue WritePrefabJson(const GameObject& root, SceneWriteReport* outReport) {
        SceneWriteReport report;
        const Scene& scene = root.GetScene();
        SceneFieldReferences references(scene, &scene.GetServices().GetAssetManager());
        WriteContext context;
        context.m_scene = &scene;
        context.m_references = &references;
        context.m_report = &report;
        context.m_isPrefabFile = true;
        context.m_prefabRoot = &root;
        // 書くのは root と子孫だけ
        std::vector<const Transform*> stack{ &root.GetTransform() };
        while (!stack.empty()) {
            const Transform* transform = stack.back();
            stack.pop_back();
            context.m_listed.insert(&transform->GetGameObject());
            for (const Transform* child : transform->GetChildren()) {
                stack.push_back(child);
            }
        }
        AppendObject(context, root);
        JsonValue materialsJson = FinishWrite(context, "Prefab file");
        JsonValue data = JsonValue::MakeObject();
        data.Set(kMaterialsKey, std::move(materialsJson));
        data.Set(kObjectsKey, std::move(context.m_objects));
        JsonValue file = JsonValue::MakeObject();
        file.Set(kFormatKey, JsonValue(kPrefabFileFormat));
        file.Set(kVersionKey, JsonValue(kPrefabFileVersion));
        file.Set(kDataKey, std::move(data));
        if (outReport != nullptr) {
            *outReport = std::move(report);
        }
        return file;
    }

    bool ReadPrefabJsonAsScene(Scene& scene, const JsonValue& json, SceneReadReport& outReport) {
        outReport = SceneReadReport{};
        const JsonValue* data = CheckEnvelope(json, kPrefabFileFormat, kPrefabFileVersion, "Prefab file");
        if (data == nullptr) {
            return false;
        }
        ReadData(scene, *data, outReport, false);
        return true;
    }

    GameObject* InstantiatePrefab(Scene& scene, const PrefabAsset& asset, Transform* parent) {
        SceneReadReport report;
        ReadContext context;
        context.m_scene = &scene;
        context.m_report = &report;
        // 共有の持ち手（読む間、PrefabReferences がプレハブを指す。PrefabLibrary が持つ物なので、手放されない）
        const std::shared_ptr<const PrefabAsset> held(std::shared_ptr<const PrefabAsset>(), &asset);
        const JsonValue* objects = asset.m_json.Find(kDataKey)->Find(kObjectsKey);
        const JsonValue* rootJson = nullptr;
        for (std::size_t i = 0; i < objects->GetSize() && rootJson == nullptr; ++i) {
            const JsonValue* parentJson = objects->At(i)->Find(kParentKey);
            rootJson = parentJson == nullptr || parentJson->IsNull() ? objects->At(i) : nullptr;
        }
        if (rootJson == nullptr) {
            return nullptr;
        }
        GameObject* root = CreatePrefabObjects(context, held, std::nullopt, *rootJson, nullptr);
        if (root == nullptr) {
            return nullptr;
        }
        // 根は、親の下に、プレハブの根の Transform（親からの値）で置く
        if (parent != nullptr) {
            root->GetTransform().SetParent(parent, false);
        }
        if (const JsonValue* transformJson = rootJson->Find(kTransformKey)) {
            AppendFieldWarnings(report, ReadFieldsFromJson(GetTransformFields(), &root->GetTransform(), *transformJson, DescribeObject(*root) + " transform"));
        }
        AddComponents(context);
        SceneFieldReferences references(scene, &scene.GetServices().GetAssetManager());
        ReadComponentFieldValues(context, &references);
        return root;
    }

    bool ConvertToPrefabInstance(GameObject& root, const PrefabAsset& asset) {
        Scene& scene = root.GetScene();
        const JsonValue* objects = asset.m_json.Find(kDataKey)->Find(kObjectsKey);
        std::vector<PrefabInstance::Entry> entries;
        // プレハブの中の ID は、書いたときの物の ID（WritePrefabJson）。木の中の同じ ID の物を引く
        for (std::size_t i = 0; i < objects->GetSize(); ++i) {
            const JsonValue* idJson = objects->At(i)->Find(kIdKey);
            const std::optional<ObjectId> prefabId = idJson != nullptr && idJson->IsString() ? ParseObjectId(idJson->GetString()) : std::nullopt;
            GameObject* object = prefabId ? scene.FindById(*prefabId) : nullptr;
            if (object == nullptr) {
                ENGINE_LOG_WARN(std::format("the object {} of the prefab {} is not in the scene; the objects are not made a placed prefab.", idJson != nullptr ? idJson->GetString() : "?", asset.m_path));
                return false;
            }
            entries.push_back({ *prefabId, object->GetHandle() });
        }
        // 子の ID を、置いた物の ID の形にする（読み直しても同じ ID になるように）
        for (const PrefabInstance::Entry& entry : entries) {
            GameObject* object = scene.Resolve(entry.m_object);
            if (object != &root) {
                static_cast<void>(scene.TrySetObjectId(*object, PrefabInstance::MakeInstanceObjectId(root.GetId(), entry.m_prefabId)));
            }
        }
        PrefabInstance& instance = root.AddComponent<PrefabInstance>();
        instance.SetPrefabPath(asset.m_path);
        instance.SetEntries(std::move(entries));
        return true;
    }

    std::vector<std::string> FindPrefabOverrideFields(const Component& component) {
        std::vector<std::string> names;
        const std::optional<PrefabLookup> lookup = FindPrefabLookup(component);
        const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component.GetTypeId());
        if (!lookup || registration == nullptr || registration->m_fields == nullptr) {
            return names;
        }
        const Scene& scene = component.GetScene();
        PrefabReferences compare(scene, &scene.GetServices().GetAssetManager(), *lookup->m_asset, lookup->m_instance->GetEntries());
        const JsonValue* prefabFields = lookup->m_prefabComponent->Find(kFieldsKey);
        const void* target = registration->m_toConstObject(component);
        for (const FieldInfo& field : registration->m_fields->m_fields) {
            if (!field.m_isSaved) {
                continue;
            }
            const JsonValue* prefab = prefabFields != nullptr ? FindFieldValue(field, *prefabFields) : nullptr;
            if (prefab == nullptr || !(ToFileFieldValue(field, field.GetValue(target, &compare)) == *prefab)) {
                names.push_back(field.m_name);
            }
        }
        return names;
    }

    bool RevertPrefabOverride(Component& component, std::string_view fieldName) {
        const std::optional<PrefabLookup> lookup = FindPrefabLookup(component);
        const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component.GetTypeId());
        if (!lookup || registration == nullptr || registration->m_fields == nullptr) {
            return false;
        }
        const FieldInfo* field = registration->m_fields->Find(fieldName);
        const JsonValue* prefabFields = lookup->m_prefabComponent->Find(kFieldsKey);
        const JsonValue* prefab = field != nullptr && prefabFields != nullptr ? FindFieldValue(*field, *prefabFields) : nullptr;
        if (prefab == nullptr) {
            return false;
        }
        Scene& scene = component.GetScene();
        PrefabReferences references(scene, &scene.GetServices().GetAssetManager(), *lookup->m_asset, lookup->m_instance->GetEntries());
        return field->TrySetValue(registration->m_toObject(component), FromFileFieldValue(*field, *prefab), nullptr, &references);
    }
} // namespace Engine
