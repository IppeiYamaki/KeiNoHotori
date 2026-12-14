#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/ObjectId.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"

namespace Engine {
    /// @brief プレハブを置いた物の印（根の物に付く。エンジン化の E2 ⑥。問 ⑥-1 の A）。
    /// @note  プレハブのパスと、プレハブの中の物の元の ID（プレハブのファイルの ID）と置いた物の表を持つ。Scene のファイルを書くときは、この Component を
    ///        書かず、根の物を「置いた物」の形（パスと、プレハブの値との差分）で書く。読み手（ReadSceneJson と Scene::Instantiate）が付ける。
    ///        登録の分類は "Internal"（エディターの「Component を足す」の一覧には出さない）。欄の表はパスだけで、読むだけ。
    class PrefabInstance final : public Component {
    public:
        /// @brief プレハブの中の物 1 つ（元の ID と、置いた物）。
        struct Entry final {
            ObjectId m_prefabId;       ///< プレハブのファイルの中の ID
            GameObjectHandle m_object;         ///< 置いた物（根を含む）
        };

        PrefabInstance() = default;

        /// @brief 欄の表（プレハブのパス。読むだけ。エンジン化の E2 ⑥）。
        static void Describe(TypeBuilder<PrefabInstance>& t);

        /// @brief プレハブのパス（Assets からの相対パス。/ 区切りの UTF-8）。
        [[nodiscard]] const std::string& GetPrefabPath() const { return m_prefabPath; }
        void SetPrefabPath(std::string prefabPath) { m_prefabPath = std::move(prefabPath); }

        /// @brief プレハブの中の物の表（読み手が入れる）。
        [[nodiscard]] const std::vector<Entry>& GetEntries() const { return m_entries; }
        void SetEntries(std::vector<Entry> entries) { m_entries = std::move(entries); }

        /// @brief 置いた物の、プレハブの中の ID（この置いた物の物でなければ kNoObjectId）。
        [[nodiscard]] ObjectId FindPrefabId(GameObjectHandle object) const;

        /// @brief プレハブの中の ID の、置いた物（無ければ空の Handle）。
        [[nodiscard]] GameObjectHandle FindObject(ObjectId prefabId) const;

        /// @brief 置いた物の子の ID（置いた物の ID とプレハブの中の ID を FNV-1a で混ぜた物。読み直しても同じになる）。
        [[nodiscard]] static ObjectId MakeInstanceObjectId(ObjectId instanceId, ObjectId prefabId);

    private:
        std::string m_prefabPath;
        std::vector<Entry> m_entries;
    };
} // namespace Engine
