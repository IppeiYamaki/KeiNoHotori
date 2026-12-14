#include "Engine/Scene/Components/PrefabInstance.h"

#include <cstdint>
#include <initializer_list>

#include "Engine/Scene/Reflection/ComponentRegistration.h"

namespace Engine {
    void PrefabInstance::Describe(TypeBuilder<PrefabInstance>& t) {
        // パスは読むだけ（置き直すのはエディターの「プレハブを解く」など。E3）
        t.Property("prefab", [](const PrefabInstance& instance) { return instance.m_prefabPath; }, [](PrefabInstance&, const std::string&) {})
            .Label("プレハブ", "Prefab")
            .ReadOnly();
    }

    ObjectId PrefabInstance::FindPrefabId(GameObjectHandle object) const {
        for (const Entry& entry : m_entries) {
            if (entry.m_object == object) {
                return entry.m_prefabId;
            }
        }
        return ObjectId();
    }

    GameObjectHandle PrefabInstance::FindObject(ObjectId prefabId) const {
        for (const Entry& entry : m_entries) {
            if (entry.m_prefabId == prefabId) {
                return entry.m_object;
            }
        }
        return GameObjectHandle();
    }

    ObjectId PrefabInstance::MakeInstanceObjectId(ObjectId instanceId, ObjectId prefabId) {
        // FNV-1a（64 ビット）で、置いた物の ID とプレハブの中の ID の 16 バイトを混ぜる（0 は無しの ID なので避ける）
        constexpr std::uint64_t kOffsetBasis = 14695981039346656037ULL;
        constexpr std::uint64_t kPrime = 1099511628211ULL;
        std::uint64_t hash = kOffsetBasis;
        for (const std::uint64_t value : { instanceId.GetValue(), prefabId.GetValue() }) {
            for (int shift = 0; shift < 64; shift += 8) {
                hash ^= (value >> shift) & 0xFFu;
                hash *= kPrime;
            }
        }
        return ObjectId(hash == 0 ? 1 : hash);
    }

    ENGINE_REGISTER_COMPONENT(PrefabInstance, "Internal");
} // namespace Engine
