#include "Engine/Scene/Serialization/SceneFieldReferences.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <string_view>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief Scene の中の Material の参照の頭（"#m<番号>"）。
        constexpr std::string_view kSceneMaterialPrefix = "#m";
    } // namespace

    SceneFieldReferences::SceneFieldReferences(const Scene& scene, AssetManager* assets) : m_scene(&scene), m_assets(assets) {}

    void SceneFieldReferences::SetSceneMaterials(std::vector<std::shared_ptr<Material>> materials) { m_sceneMaterials = std::move(materials); }

    std::string SceneFieldReferences::FormatSceneMaterialReference(std::size_t index) { return std::format("{}{}", kSceneMaterialPrefix, index + 1); }

    JsonValue SceneFieldReferences::WriteAssetReference(AssetKind kind, const std::shared_ptr<const void>& asset) {
        JsonValue reference = m_assets != nullptr ? m_assets->FindAssetReference(kind, asset.get()) : JsonValue(nullptr);
        if (reference.IsNull() && kind == AssetKind::Material && asset != nullptr) {
            // 資産（.material.json）でない Material は、Scene の中の表に入れる（同じ物は同じ番号）
            const auto found = std::ranges::find_if(m_sceneMaterials, [&asset](const std::shared_ptr<Material>& material) { return material.get() == asset.get(); });
            std::size_t index = static_cast<std::size_t>(found - m_sceneMaterials.begin());
            if (found == m_sceneMaterials.end()) {
                m_sceneMaterials.push_back(std::const_pointer_cast<Material>(std::static_pointer_cast<const Material>(asset)));
            }
            return JsonValue(FormatSceneMaterialReference(index));
        }
        if (reference.IsNull()) {
            NoteUnwrittenAsset();
        }
        return reference;
    }

    void SceneFieldReferences::NoteUnwrittenAsset() { m_unwrittenAssets.push_back(std::format("{} / {}", m_currentOwner, m_currentField)); }

    std::string SceneFieldReferences::DescribeObjectReference(const JsonValue& reference) const {
        const std::optional<ObjectId> id = reference.IsString() ? ParseObjectId(reference.GetString()) : std::nullopt;
        const GameObject* object = id ? m_scene->FindById(*id) : nullptr;
        return object != nullptr ? object->GetName() : std::string(reference.GetString());
    }

    std::shared_ptr<const void> SceneFieldReferences::ReadAssetReference(AssetKind kind, const JsonValue& reference) {
        if (kind == AssetKind::Material && reference.IsString() && reference.GetString().starts_with(kSceneMaterialPrefix)) {
            // Scene の中の Material（"#m<番号>"。番号は 1 から）
            const std::string_view number = reference.GetString().substr(kSceneMaterialPrefix.size());
            std::size_t index = 0;
            const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), index);
            if (number.empty() || error != std::errc{} || end != number.data() + number.size() || index == 0 || index > m_sceneMaterials.size() ||
                m_sceneMaterials[index - 1] == nullptr) {
                ENGINE_LOG_WARN(std::format("the material {} is not in the scene's materials; the field is left empty.", reference.GetString()));
                return nullptr;
            }
            return m_sceneMaterials[index - 1];
        }
        if (m_assets == nullptr) {
            ENGINE_LOG_WARN("asset references cannot be read without an AssetManager; the field is left empty.");
            return nullptr;
        }
        return m_assets->LoadAssetReference(kind, reference);
    }

    JsonValue SceneFieldReferences::WriteObjectReference(GameObjectHandle handle) {
        const GameObject* object = m_scene->Resolve(handle);
        if (object == nullptr) {
            ++m_missingObjectCount;
            return JsonValue(nullptr);
        }
        return JsonValue(FormatObjectId(object->GetId()));
    }

    std::optional<GameObjectHandle> SceneFieldReferences::ReadObjectReference(const JsonValue& reference) {
        const std::optional<ObjectId> id = reference.IsString() ? ParseObjectId(reference.GetString()) : std::nullopt;
        if (!id) {
            return std::nullopt;
        }
        const GameObject* object = nullptr;
        if (m_objectsByFileId != nullptr) {
            const auto found = m_objectsByFileId->find(*id);
            object = found != m_objectsByFileId->end() ? found->second : nullptr;
            if (object == nullptr && m_fallsBackToScene) {
                object = m_scene->FindById(*id);
            }
        }
        else {
            object = m_scene->FindById(*id);
        }
        if (object == nullptr) {
            ++m_missingObjectCount;
            ENGINE_LOG_WARN(std::format("the object {} referred to by a field is not in the scene; the field is left empty.", reference.GetString()));
            return GameObjectHandle();
        }
        return object->GetHandle();
    }
} // namespace Engine
