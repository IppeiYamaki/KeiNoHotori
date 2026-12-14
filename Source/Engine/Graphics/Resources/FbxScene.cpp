#include "Engine/Graphics/Resources/FbxScene.h"

#include <algorithm>
#include <numeric>
#include <optional>

namespace Engine {
    namespace {
        /// @brief P のノードの、値が始まる位置（名前、型、ラベル、フラグの後）。
        constexpr std::size_t kPropertyValueIndex = 4;

        /// @brief 物の名前の区切り（「名前 0x00 0x01 種類」）。
        constexpr std::string_view kNameSeparator("\x00\x01", 2);

        /// @brief 物の名前（2 つ目の値）から、名前の部分を取る。
        [[nodiscard]] std::string_view StripClassSuffix(std::string_view fullName) {
            const std::size_t separator = fullName.find(kNameSeparator);
            return separator == std::string_view::npos ? fullName : fullName.substr(0, separator);
        }
    } // namespace

    const FbxNode* FindFbxProperty(const FbxNode* properties70, std::string_view name) {
        if (properties70 == nullptr) {
            return nullptr;
        }
        for (const FbxNode& entry : properties70->m_children) {
            if (entry.m_name == "P" && entry.GetString(0) == name) {
                return &entry;
            }
        }
        return nullptr;
    }

    FbxScene::FbxScene(const FbxDocument& document) {
        const FbxNode& root = document.m_root;
        if (const FbxNode* settings = root.FindChild("GlobalSettings")) {
            m_globalProperties = settings->FindChild("Properties70");
        }
        if (const FbxNode* definitions = root.FindChild("Definitions")) {
            for (const FbxNode& objectType : definitions->m_children) {
                if (objectType.m_name != "ObjectType") {
                    continue;
                }
                const FbxNode* propertyTemplate = objectType.FindChild("PropertyTemplate");
                const FbxNode* properties = propertyTemplate != nullptr ? propertyTemplate->FindChild("Properties70") : nullptr;
                if (properties == nullptr) {
                    continue;
                }
                // 同じクラスは先の 1 つ（前の線形の探しと同じ）。欄の名前の表も、同じ名前は先の 1 つ
                const auto [found, isInserted] = m_templates.try_emplace(objectType.GetString(0));
                if (!isInserted) {
                    continue;
                }
                found->second.m_properties = properties;
                for (const FbxNode& entry : properties->m_children) {
                    if (entry.m_name == "P") {
                        found->second.m_propertyOfName.try_emplace(entry.GetString(0), &entry);
                    }
                }
            }
        }
        if (const FbxNode* objects = root.FindChild("Objects")) {
            m_hasObjectsNode = true;
            std::vector<FbxObject> found;
            found.reserve(objects->m_children.size());
            for (const FbxNode& node : objects->m_children) {
                const std::optional<std::int64_t> id = node.TryGetInteger(0);
                if (!id.has_value()) {
                    continue;
                }
                FbxObject object;
                object.m_id = *id;
                object.m_class = node.m_name;
                object.m_name = StripClassSuffix(node.GetString(1));
                object.m_subType = node.GetString(2);
                object.m_node = &node;
                found.push_back(object);
            }
            // 番号の重なる物は、Objects で先の 1 つだけを残す（番号の順に並べて、同じ番号の後ろの物に印を付ける）
            std::vector<std::uint32_t> order(found.size());
            std::iota(order.begin(), order.end(), 0u);
            std::stable_sort(order.begin(), order.end(), [&found](std::uint32_t a, std::uint32_t b) { return found[a].m_id < found[b].m_id; });
            std::vector<std::uint8_t> isDuplicate(found.size(), 0);
            for (std::size_t i = 1; i < order.size(); ++i) {
                if (found[order[i]].m_id == found[order[i - 1]].m_id) {
                    isDuplicate[order[i]] = 1;
                }
            }
            m_objects.reserve(found.size());
            for (std::size_t i = 0; i < found.size(); ++i) {
                if (isDuplicate[i] == 0) {
                    m_objects.push_back(found[i]);
                }
            }
            m_objectsById.resize(m_objects.size());
            std::iota(m_objectsById.begin(), m_objectsById.end(), 0u);
            std::sort(m_objectsById.begin(), m_objectsById.end(), [this](std::uint32_t a, std::uint32_t b) { return m_objects[a].m_id < m_objects[b].m_id; });
        }
        if (const FbxNode* connections = root.FindChild("Connections")) {
            m_connections.reserve(connections->m_children.size());
            for (const FbxNode& node : connections->m_children) {
                if (node.m_name != "C") {
                    continue;
                }
                const std::string_view kind = node.GetString(0);
                const std::optional<std::int64_t> child = node.TryGetInteger(1);
                const std::optional<std::int64_t> parent = node.TryGetInteger(2);
                if (!child.has_value() || !parent.has_value()) {
                    continue;
                }
                // 物 → 物（OO）と、物 → 物の欄（OP。欄の名前のある物だけ）を読む。欄から始まるつながり（PO、PP）は読まない
                if (kind == "OO") {
                    m_connections.push_back({ *child, *parent, {} });
                }
                else if (kind == "OP" && !node.GetString(3).empty()) {
                    m_connections.push_back({ *child, *parent, node.GetString(3) });
                }
            }
            m_connectionsByParent.resize(m_connections.size());
            std::iota(m_connectionsByParent.begin(), m_connectionsByParent.end(), 0u);
            m_connectionsByChild = m_connectionsByParent;
            std::stable_sort(m_connectionsByParent.begin(), m_connectionsByParent.end(),
                [this](std::uint32_t a, std::uint32_t b) { return m_connections[a].m_parent < m_connections[b].m_parent; });
            std::stable_sort(m_connectionsByChild.begin(), m_connectionsByChild.end(),
                [this](std::uint32_t a, std::uint32_t b) { return m_connections[a].m_child < m_connections[b].m_child; });
        }
    }

    const FbxObject* FbxScene::FindObject(std::int64_t id) const {
        const auto found = std::lower_bound(m_objectsById.begin(), m_objectsById.end(), id, [this](std::uint32_t index, std::int64_t value) { return m_objects[index].m_id < value; });
        if (found == m_objectsById.end() || m_objects[*found].m_id != id) {
            return nullptr;
        }
        return &m_objects[*found];
    }

    std::vector<const FbxObject*> FbxScene::GetChildren(std::int64_t parentId, std::string_view childClass, std::string_view property) const {
        std::vector<const FbxObject*> children;
        auto it = std::lower_bound(m_connectionsByParent.begin(), m_connectionsByParent.end(), parentId,
            [this](std::uint32_t index, std::int64_t value) { return m_connections[index].m_parent < value; });
        for (; it != m_connectionsByParent.end() && m_connections[*it].m_parent == parentId; ++it) {
            const FbxConnection& connection = m_connections[*it];
            if (connection.m_property != property) {
                continue;
            }
            const FbxObject* child = FindObject(connection.m_child);
            if (child != nullptr && (childClass.empty() || child->m_class == childClass)) {
                children.push_back(child);
            }
        }
        return children;
    }

    std::vector<const FbxObject*> FbxScene::GetParents(std::int64_t childId, std::string_view parentClass) const {
        std::vector<const FbxObject*> parents;
        auto it = std::lower_bound(m_connectionsByChild.begin(), m_connectionsByChild.end(), childId,
            [this](std::uint32_t index, std::int64_t value) { return m_connections[index].m_child < value; });
        for (; it != m_connectionsByChild.end() && m_connections[*it].m_child == childId; ++it) {
            const FbxObject* parent = FindObject(m_connections[*it].m_parent);
            if (parent != nullptr && (parentClass.empty() || parent->m_class == parentClass)) {
                parents.push_back(parent);
            }
        }
        return parents;
    }

    std::vector<FbxConnection> FbxScene::GetConnectionsOfChild(std::int64_t childId) const {
        std::vector<FbxConnection> connections;
        auto it = std::lower_bound(m_connectionsByChild.begin(), m_connectionsByChild.end(), childId,
            [this](std::uint32_t index, std::int64_t value) { return m_connections[index].m_child < value; });
        for (; it != m_connectionsByChild.end() && m_connections[*it].m_child == childId; ++it) {
            connections.push_back(m_connections[*it]);
        }
        return connections;
    }

    const FbxScene::Template* FbxScene::FindTemplate(std::string_view objectClass) const {
        const auto found = m_templates.find(objectClass);
        return found != m_templates.end() ? &found->second : nullptr;
    }

    const FbxNode* FbxScene::FindProperty(const FbxObject& object, std::string_view name) const {
        if (object.m_node != nullptr) {
            if (const FbxNode* own = FindFbxProperty(object.m_node->FindChild("Properties70"), name)) {
                return own;
            }
        }
        // 既定の値は、作るときに作った欄の名前の表で引く（物ごと・欄ごとに引くので、全部の欄をなめない。レビューの C3）
        if (const Template* entry = FindTemplate(object.m_class)) {
            const auto found = entry->m_propertyOfName.find(name);
            return found != entry->m_propertyOfName.end() ? found->second : nullptr;
        }
        return nullptr;
    }

    double FbxScene::GetNumber(const FbxObject& object, std::string_view name, double fallback) const {
        const FbxNode* property = FindProperty(object, name);
        return property != nullptr ? property->TryGetNumber(kPropertyValueIndex).value_or(fallback) : fallback;
    }

    std::int64_t FbxScene::GetInteger(const FbxObject& object, std::string_view name, std::int64_t fallback) const {
        const FbxNode* property = FindProperty(object, name);
        return property != nullptr ? property->TryGetInteger(kPropertyValueIndex).value_or(fallback) : fallback;
    }

    FbxVector3 FbxScene::GetVector3(const FbxObject& object, std::string_view name, const FbxVector3& fallback) const {
        const FbxNode* property = FindProperty(object, name);
        if (property == nullptr) {
            return fallback;
        }
        const std::optional<double> x = property->TryGetNumber(kPropertyValueIndex);
        const std::optional<double> y = property->TryGetNumber(kPropertyValueIndex + 1);
        const std::optional<double> z = property->TryGetNumber(kPropertyValueIndex + 2);
        if (!x.has_value() || !y.has_value() || !z.has_value()) {
            return fallback;
        }
        return { *x, *y, *z };
    }

    double FbxScene::GetGlobalNumber(std::string_view name, double fallback) const {
        const FbxNode* property = FindFbxProperty(m_globalProperties, name);
        return property != nullptr ? property->TryGetNumber(kPropertyValueIndex).value_or(fallback) : fallback;
    }

    std::int64_t FbxScene::GetGlobalInteger(std::string_view name, std::int64_t fallback) const {
        const FbxNode* property = FindFbxProperty(m_globalProperties, name);
        return property != nullptr ? property->TryGetInteger(kPropertyValueIndex).value_or(fallback) : fallback;
    }
} // namespace Engine
