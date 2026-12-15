#include "Engine/DebugTools/MaterialAssetInspect.h"

#if ENGINE_DEBUG_TOOLS

#include <cwctype>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Reflection/FieldInfo.h"
#include "Engine/Scene/Reflection/FieldReferences.h"
#include "Engine/Scene/Reflection/TypeRegistry.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    namespace {
        /// @brief 欄の値を読むときに、Material の資産の参照が目当ての物かだけを見る口（参照の文字は作らない）。
        class MaterialUseFinder final : public IFieldReferenceResolver {
        public:
            explicit MaterialUseFinder(const Material& target) : m_target(&target) {}

            [[nodiscard]] JsonValue WriteAssetReference(AssetKind kind, const std::shared_ptr<const void>& asset) override {
                m_isFound = m_isFound || (kind == AssetKind::Material && asset.get() == m_target);
                return JsonValue();
            }
            [[nodiscard]] std::shared_ptr<const void> ReadAssetReference([[maybe_unused]] AssetKind kind, [[maybe_unused]] const JsonValue& reference) override { return nullptr; }
            [[nodiscard]] JsonValue WriteObjectReference([[maybe_unused]] GameObjectHandle handle) override { return JsonValue(); }
            [[nodiscard]] std::optional<GameObjectHandle> ReadObjectReference([[maybe_unused]] const JsonValue& reference) override { return std::nullopt; }

            [[nodiscard]] bool IsFound() const { return m_isFound; }
            void Reset() { m_isFound = false; }

        private:
            const Material* m_target = nullptr;
            bool m_isFound = false;
        };

        /// @brief Material の資産を持つ欄か（Asset と、中身が Asset の Optional・Array で、種類が Material）。
        [[nodiscard]] bool IsMaterialField(const FieldInfo& field) {
            if (field.m_assetKind != AssetKind::Material) {
                return false;
            }
            return field.m_kind == FieldKind::Asset
                || ((field.m_kind == FieldKind::Optional || field.m_kind == FieldKind::Array) && field.m_elementKind == FieldKind::Asset);
        }
    } // namespace

    bool IsMaterialAssetFile(const std::filesystem::path& path) {
        std::wstring name = path.filename().wstring();
        const std::wstring_view suffix(kMaterialAssetFileSuffix);
        if (name.size() <= suffix.size()) {
            return false;
        }
        for (wchar_t& c : name) {
            c = static_cast<wchar_t>(std::towlower(static_cast<std::wint_t>(c)));
        }
        return std::wstring_view(name).ends_with(suffix);
    }

    std::size_t CountMaterialAssetUsers(const Scene& scene, const Material& material) {
        MaterialUseFinder finder(material);
        std::size_t count = 0;
        for (const GameObject* object : scene.GetObjects()) {
            if (object->IsPendingDestroy()) {
                continue;
            }
            finder.Reset();
            for (const Component* component : object->GetComponents()) {
                if (component->IsPendingDestroy()) {
                    continue;
                }
                const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component->GetTypeId());
                if (registration == nullptr || registration->m_fields == nullptr || registration->m_toConstObject == nullptr) {
                    continue;
                }
                const void* const fieldsObject = registration->m_toConstObject(*component);
                for (const FieldInfo& field : registration->m_fields->m_fields) {
                    if (IsMaterialField(field)) {
                        static_cast<void>(field.GetValue(fieldsObject, &finder));
                    }
                }
                if (finder.IsFound()) {
                    break;
                }
            }
            count += finder.IsFound() ? 1 : 0;
        }
        return count;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
