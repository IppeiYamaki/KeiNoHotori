#pragma once

#include <type_traits>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/ComponentTypeId.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Reflection/TypeBuilder.h"
#include "Engine/Scene/Reflection/TypeRegistry.h"

namespace Engine::Detail {
    /// @brief 既定のコンストラクタで T を作って object に足す（TypeRegistry の足す関数）。
    template <class T>
    [[nodiscard]] Component& AddRegisteredComponent(GameObject& object) {
        return object.AddComponent<T>();
    }

    /// @brief Component を、欄の表の読み書きの関数が受ける型（T）のポインタにする（型は登録の表が ID で確かめてから呼ぶ）。
    template <class T>
    [[nodiscard]] void* ToRegisteredObject(Component& component) {
        return static_cast<T*>(&component);
    }

    template <class T>
    [[nodiscard]] const void* ToRegisteredConstObject(const Component& component) {
        return static_cast<const T*>(&component);
    }

    /// @brief T の欄の表を作る（public の static void Describe(TypeBuilder<T>&) があれば呼ぶ。無ければ空の表。登録した型はいつも表を持つ）。
    /// @note  private か protected の Describe は、ここから見えないので、知らせずに空の表になる（Describe は public に置く）。
    template <class T>
    [[nodiscard]] std::shared_ptr<const FieldList> MakeComponentFieldList() {
        auto list = std::make_shared<FieldList>();
        if constexpr (requires(TypeBuilder<T>& builder) { T::Describe(builder); }) {
            TypeBuilder<T> builder(*list);
            T::Describe(builder);
        }
        return list;
    }

    /// @brief ENGINE_REGISTER_COMPONENT が作る、型を 1 つ登録する物（静的な初期化で登録する）。
    template <class T>
    class ComponentRegistrar final {
    public:
        ComponentRegistrar(const char* category, const char* sourceFile) {
            static_assert(std::is_base_of_v<Component, T>, "ENGINE_REGISTER_COMPONENT: the type must derive from Engine::Component.");
            static_assert(std::is_default_constructible_v<T>, "ENGINE_REGISTER_COMPONENT: the type needs a default constructor (FW12-ARC-004, engine E1).");
            ComponentTypeRegistration registration;
            registration.m_typeId = ComponentTypeId::Get<T>();
            registration.m_category = category;
            registration.m_sourceFile = sourceFile;
            registration.m_addTo = &AddRegisteredComponent<T>;
            registration.m_fields = MakeComponentFieldList<T>();
            registration.m_toObject = &ToRegisteredObject<T>;
            registration.m_toConstObject = &ToRegisteredConstObject<T>;
            static_cast<void>(TypeRegistry::RegisterComponent(registration));
        }
    };
} // namespace Engine::Detail

#define ENGINE_REGISTER_COMPONENT_CONCAT_INNER(a, b) a##b
#define ENGINE_REGISTER_COMPONENT_CONCAT(a, b) ENGINE_REGISTER_COMPONENT_CONCAT_INNER(a, b)

/// @brief Component の型を、名前から足せる型として登録する（エンジン化の E1 ①）。型の .cpp の名前空間の中か外に 1 行書く。
/// @param Type     Component の型（既定のコンストラクタが要る）
/// @param Category エディターの「Component を足す」の一覧の分類（文字の定数。例: "Rendering"、"Game"）
/// @note  行の終わりに ; を書く（例: ENGINE_REGISTER_COMPONENT(Spinner, "Game");）。登録は静的な初期化で行う（main の前）。
///        同じ型を 2 回登録しない。匿名の名前空間の型は登録できない（FW12-ARC-004）。
#define ENGINE_REGISTER_COMPONENT(Type, Category)                                                                                                          \
    namespace {                                                                                                                                           \
        const ::Engine::Detail::ComponentRegistrar<Type> ENGINE_REGISTER_COMPONENT_CONCAT(s_componentRegistrar_, __LINE__)((Category), __FILE__);         \
    }                                                                                                                                                     \
    static_assert(true, "ENGINE_REGISTER_COMPONENT needs a semicolon")
