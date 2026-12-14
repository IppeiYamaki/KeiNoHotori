#include "Engine/Scene/ComponentTypeId.h"

#include <cstring>
#include <deque>
#include <format>
#include <initializer_list>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 型の名前 → 番号の表。起動した後に増えるだけの型 ID の表なので、関数の中の static を使ってよい（CPP-OWN-005。前の番号のカウンタと同じ扱い）。
        /// @note  名前は表が std::string で持ち、ID はその中を指す（type_info の文字は、それを持つモジュールを外すと消えるため。E4 の DLL の差し替え）。
        struct ComponentTypeRegistry {
            std::mutex m_mutex;
            std::map<std::string, std::uint32_t, std::less<>> m_valuesByName; ///< std::map の鍵は動かないので、ID が c_str() を指してよい
            std::unordered_map<std::uint64_t, const std::string*> m_namesByHash;
            std::deque<std::string> m_anonymousNames; ///< 匿名の名前空間の型の名前（名前で束ねないので、型ごとに 1 つ持つ。deque は足しても前の要素が動かない）
            std::uint32_t m_nextValue = 0;
        };

        /// @brief 名前の表。わざと消さない（終わりの処理の静的な物のデストラクタや、終わりの間も動く裏のスレッドが、GetName や Get を呼んでも、
        ///        消えた文字と mutex に触れないように。プロセスの終わりに OS が返す）。
        [[nodiscard]] ComponentTypeRegistry& GetRegistry() {
            static ComponentTypeRegistry* const s_registry = new ComponentTypeRegistry();
            return *s_registry;
        }

        /// @brief MSVC が匿名の名前空間の型の名前に付ける印（どの翻訳単位でも同じ文字になる）。
        constexpr std::string_view kAnonymousNamespaceMark = "`anonymous namespace'";
    } // namespace

    std::uint64_t ComponentTypeId::ComputeStableHash(const char* name) {
        // FNV-1a（64 ビット）。式を変えると保存した鍵が読めなくなるので変えない
        constexpr std::uint64_t kOffsetBasis = 14695981039346656037ull;
        constexpr std::uint64_t kPrime = 1099511628211ull;
        std::uint64_t hash = kOffsetBasis;
        for (const char* p = name; *p != '\0'; ++p) {
            hash ^= static_cast<unsigned char>(*p);
            hash *= kPrime;
        }
        return hash;
    }

    ComponentTypeId ComponentTypeId::FindOrAdd(const char* name) {
        ComponentTypeRegistry& registry = GetRegistry();
        const std::uint64_t hash = ComputeStableHash(name);
        const std::scoped_lock lock(registry.m_mutex);
        if (std::string_view(name).find(kAnonymousNamespaceMark) != std::string_view::npos) {
            // 匿名の名前空間の型は、別の .cpp の同じ名前の別の型と名前が同じになる。名前で束ねると別の型が同じ番号になるので、型ごとに新しい番号を振る
            // （匿名の型は翻訳単位の中だけの物で、DLL をまたいで同じ型になることは無い。名前は保存に使えない（E1 の登録で断る））
            const std::string& stored = registry.m_anonymousNames.emplace_back(name);
            return ComponentTypeId(registry.m_nextValue++, stored.c_str(), hash);
        }
        auto it = registry.m_valuesByName.find(std::string_view(name));
        if (it == registry.m_valuesByName.end()) {
            it = registry.m_valuesByName.emplace(name, registry.m_nextValue++).first;
            const auto [hashIt, isInserted] = registry.m_namesByHash.emplace(hash, &it->first);
            if (!isInserted) {
                // 別の名前でハッシュがぶつかった（ファイルの鍵が区別できない）。番号は名前ごとに別なので、型の判定は壊れない
                ENGINE_LOG_ERROR(std::format("Component type name hash collision: '{}' and '{}'.", *hashIt->second, it->first));
            }
            ENGINE_ASSERT(isInserted, "Component type name hash collision.");
        }
        return ComponentTypeId(it->second, it->first.c_str(), hash);
    }

    const char* ComponentTypeId::TrimTypeKeyword(const char* typeName) {
        for (const char* keyword : { "class ", "struct " }) {
            const std::size_t length = std::strlen(keyword);
            if (std::strncmp(typeName, keyword, length) == 0) {
                return typeName + length;
            }
        }
        return typeName;
    }
} // namespace Engine
