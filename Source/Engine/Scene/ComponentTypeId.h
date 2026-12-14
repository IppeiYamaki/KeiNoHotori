#pragma once

#include <cstdint>
#include <type_traits>
#include <typeinfo>

namespace Engine {
    /// @brief Component の型ごとに振る ID。型の判定に dynamic_cast を使わないためのもの（FW12-ARC-004）。
    /// @note  型ごとに、安定した名前（GetName。typeid(T).name() から "class " と "struct " を外した物。例: "Engine::MeshRenderer"、"Spinner"）と、
    ///        その 64 ビットのハッシュ（GetStableHash）を持つ。名前とハッシュは Debug でも Release でも同じで、保存やファイルの鍵に使ってよい。
    ///        ただし匿名の名前空間の型は、名前が別の .cpp の同じ名前の型と同じになるので、名前で束ねず型ごとに別の番号にする（名前は保存に使えない）。
    ///        番号（GetValue。型ごとの表の添字）は、名前で引く 1 つの表から、その名前が初めて来た順に 0 から振る。実行ごとに同じ番号になるとは
    ///        限らないので、番号は保存しない。名前で引くので、モジュール（exe と DLL）をまたいで同じ型の Get を呼んでも同じ番号になる（エンジン化の E0 ①）。
    class ComponentTypeId final {
    public:
        /// @brief まだ型が決まっていない ID。どの型の ID とも一致しない。
        constexpr ComponentTypeId() = default;

        /// @brief 型 T の ID。const や volatile を付けた型は、付けない型と同じ ID になる。
        /// @note  名前の表を引くのは、そのモジュールで型ごとに初めて呼ばれた 1 回だけ（関数の中の static に覚える）。
        template <class T>
        [[nodiscard]] static ComponentTypeId Get() {
            if constexpr (!std::is_same_v<T, std::remove_cv_t<T>>) {
                return Get<std::remove_cv_t<T>>();
            }
            else {
                static const ComponentTypeId id = FindOrAdd(TrimTypeKeyword(typeid(T).name()));
                return id;
            }
        }

        /// @brief 番号（型ごとの表の添字に使う）。起動ごとに変わりうるので保存しない。
        [[nodiscard]] std::uint32_t GetValue() const { return m_value; }

        /// @brief 安定した型の名前（名前空間を含む。例: "Engine::Collider"）。
        /// @return プログラムが終わるまで有効な文字列（名前の表が持つ）。型が決まっていない ID なら ""
        [[nodiscard]] const char* GetName() const { return m_name; }

        /// @brief 名前の 64 ビットの FNV-1a。型が決まっていない ID なら 0。
        [[nodiscard]] std::uint64_t GetStableHash() const { return m_stableHash; }

#if ENGINE_DEBUG_TOOLS
        /// @brief デバッグ表示用の型の名前。GetName と同じ（E1 で呼び所を GetName に替えて消す）。
        [[nodiscard]] const char* GetDebugName() const { return m_name; }
#endif

        /// @brief 型の名前の 64 ビットの FNV-1a（GetStableHash と同じ式。ファイルの鍵を名前から作るとき用）。
        [[nodiscard]] static std::uint64_t ComputeStableHash(const char* name);

        /// @brief 同じ型の ID か（番号だけを比べる）。
        [[nodiscard]] bool operator==(const ComponentTypeId& rhs) const { return m_value == rhs.m_value; }

    private:
        static constexpr std::uint32_t kInvalidValue = UINT32_MAX;

        ComponentTypeId(std::uint32_t value, const char* name, std::uint64_t stableHash) : m_value(value), m_name(name), m_stableHash(stableHash) {}

        /// @brief 名前の表を引き、無ければ次の番号で足す（スレッドをまたいで呼んでよい）。
        /// @note  別の名前でハッシュがぶつかったら、アサートと Error のログを出し、番号は名前ごとに別に振る。
        [[nodiscard]] static ComponentTypeId FindOrAdd(const char* name);

        /// @brief MSVC の type_info::name() の先頭の "class " か "struct " を飛ばしたポインタ（確保しない）。
        [[nodiscard]] static const char* TrimTypeKeyword(const char* typeName);

        std::uint32_t m_value = kInvalidValue;
        const char* m_name = "";        ///< 名前の表が持つ文字列を指す（プログラムが終わるまで残る）
        std::uint64_t m_stableHash = 0; ///< m_name の FNV-1a
    };
} // namespace Engine
