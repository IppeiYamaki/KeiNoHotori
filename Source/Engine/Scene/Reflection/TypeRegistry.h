#pragma once

#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>

#include "Engine/Scene/ComponentTypeId.h"
#include "Engine/Scene/Reflection/FieldInfo.h"

namespace Engine {
    class Component;
    class GameObject;

    /// @brief 名前から足せる Component の型の情報（ENGINE_REGISTER_COMPONENT が作る。エンジン化の E1 ①）。
    struct ComponentTypeRegistration final {
        ComponentTypeId m_typeId;                       ///< 型の ID（名前は m_typeId.GetName()。保存とファイルの鍵に使う）
        const char* m_category = "";                    ///< エディターの「Component を足す」の一覧の分類（例: "Rendering"、"Game"）
        const char* m_sourceFile = "";                  ///< 登録した .cpp のパス（__FILE__。E4 で「スクリプトを開く」に使う）
        Component& (*m_addTo)(GameObject& object) = nullptr; ///< 既定のコンストラクタで作って object に足す（AddComponent<T>() と同じ）
        std::shared_ptr<const FieldList> m_fields;           ///< 欄の表（型の Describe が作る。Describe の無い型は空の表。E1 ②）
        void* (*m_toObject)(Component& component) = nullptr; ///< Component を、欄の表の読み書きの関数が受ける型（派生の型）のポインタにする
        const void* (*m_toConstObject)(const Component& component) = nullptr; ///< m_toObject の const の版
    };

    /// @brief Component の型の登録の表（名前 → 型の情報）。エンジン化の E1 ①。
    /// @note  表は、ComponentTypeId の名前の表と同じく、関数の中の static を new で作ってわざと消さない（静的な初期化の順に頼らず、
    ///        終わりの処理の間も引ける。FW12-ARC-004 の名前の表の例外と同じ扱い）。登録は ENGINE_REGISTER_COMPONENT（静的な初期化）からだけ行う。
    ///        登録していない Component の型も、今までどおり AddComponent<T> で使える（名前から足せず、E2 で保存できないだけ）。
    class TypeRegistry final {
    public:
        TypeRegistry() = delete;

        /// @brief 型を登録する（ENGINE_REGISTER_COMPONENT から呼ぶ）。
        /// @return 登録したら true。同じ名前が登録済み、匿名の名前空間の型（名前が保存に使えない）、足す関数が無いときは Error を出して false
        static bool RegisterComponent(const ComponentTypeRegistration& registration);

        /// @brief 名前で型の情報を引く。
        /// @return 見つかった型の情報（プログラムが終わるまで有効）。無ければ nullptr
        [[nodiscard]] static const ComponentTypeRegistration* FindComponent(std::string_view name);

        /// @brief 型の ID で型の情報を引く。
        /// @return 見つかった型の情報（プログラムが終わるまで有効）。登録していない型なら nullptr
        [[nodiscard]] static const ComponentTypeRegistration* FindComponent(ComponentTypeId typeId);

        /// @brief 登録した型の一覧（名前の順）。
        [[nodiscard]] static std::vector<const ComponentTypeRegistration*> GetComponents();

        /// @brief 登録した型の数。
        [[nodiscard]] static std::size_t GetComponentCount();

        /// @brief 名前で型を引き、既定のコンストラクタで作って object に足す（AddComponent<T>() と同じく、追加待ちに入れて OnAwake を呼ぶ）。
        /// @return 足した Component。名前が登録されていなければ Error を出して nullptr
        static Component* AddComponentByName(GameObject& object, std::string_view name);
    };
} // namespace Engine
