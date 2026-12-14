#include "Engine/Scene/Reflection/TypeRegistry.h"

#include <format>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>

#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 登録の表。std::map の値は動かないので、引いた物のポインタを返してよい。
        struct ComponentTypeTable {
            std::mutex m_mutex;
            std::map<std::string, ComponentTypeRegistration, std::less<>> m_byName;
            std::unordered_map<std::uint32_t, const ComponentTypeRegistration*> m_byTypeValue; ///< 鍵は ComponentTypeId::GetValue()
        };

        /// @brief 登録の表。わざと消さない（ComponentTypeId の名前の表と同じ。静的な初期化の順に頼らず、終わりの処理の間も引けるように）。
        [[nodiscard]] ComponentTypeTable& GetTable() {
            static ComponentTypeTable* const s_table = new ComponentTypeTable();
            return *s_table;
        }

        /// @brief MSVC が匿名の名前空間の型の名前に付ける印（ComponentTypeId.cpp と同じ）。
        constexpr std::string_view kAnonymousNamespaceMark = "`anonymous namespace'";
    } // namespace

    bool TypeRegistry::RegisterComponent(const ComponentTypeRegistration& registration) {
        const std::string_view name = registration.m_typeId.GetName();
        if (name.empty() || registration.m_addTo == nullptr) {
            ENGINE_LOG_ERROR(std::format("failed: The component type registration is incomplete (name '{}').", name));
            return false;
        }
        if (name.find(kAnonymousNamespaceMark) != std::string_view::npos) {
            // 匿名の名前空間の型は、別の .cpp の同じ名前の型と名前が同じになり、保存とファイルの鍵に使えない（FW12-ARC-004）
            ENGINE_LOG_ERROR(std::format("failed: A component type in an anonymous namespace cannot be registered: '{}'.", name));
            return false;
        }
        ComponentTypeTable& table = GetTable();
        const std::scoped_lock lock(table.m_mutex);
        const auto [it, isInserted] = table.m_byName.emplace(std::string(name), registration);
        if (!isInserted) {
            ENGINE_LOG_ERROR(std::format("failed: The component type '{}' is already registered (registered in {}, again in {}).", name, it->second.m_sourceFile,
                registration.m_sourceFile));
            return false;
        }
        table.m_byTypeValue[registration.m_typeId.GetValue()] = &it->second;
        return true;
    }

    const ComponentTypeRegistration* TypeRegistry::FindComponent(std::string_view name) {
        ComponentTypeTable& table = GetTable();
        const std::scoped_lock lock(table.m_mutex);
        const auto it = table.m_byName.find(name);
        return it != table.m_byName.end() ? &it->second : nullptr;
    }

    const ComponentTypeRegistration* TypeRegistry::FindComponent(ComponentTypeId typeId) {
        ComponentTypeTable& table = GetTable();
        const std::scoped_lock lock(table.m_mutex);
        const auto it = table.m_byTypeValue.find(typeId.GetValue());
        return it != table.m_byTypeValue.end() ? it->second : nullptr;
    }

    std::vector<const ComponentTypeRegistration*> TypeRegistry::GetComponents() {
        ComponentTypeTable& table = GetTable();
        const std::scoped_lock lock(table.m_mutex);
        std::vector<const ComponentTypeRegistration*> result;
        result.reserve(table.m_byName.size());
        for (const auto& [name, registration] : table.m_byName) {
            result.push_back(&registration);
        }
        return result;
    }

    std::size_t TypeRegistry::GetComponentCount() {
        ComponentTypeTable& table = GetTable();
        const std::scoped_lock lock(table.m_mutex);
        return table.m_byName.size();
    }

    Component* TypeRegistry::AddComponentByName(GameObject& object, std::string_view name) {
        const ComponentTypeRegistration* registration = FindComponent(name);
        if (registration == nullptr) {
            ENGINE_LOG_ERROR(std::format("failed: The component type '{}' is not registered.", name));
            return nullptr;
        }
        // 足す関数は表の鍵を持たずに呼ぶ（AddComponent の OnAwake が、また表を引いてもよいように）
        return &registration->m_addTo(object);
    }
} // namespace Engine
