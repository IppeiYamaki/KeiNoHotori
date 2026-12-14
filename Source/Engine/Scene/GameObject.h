#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/ComponentTypeId.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/ObjectId.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/TagSet.h"

namespace Engine {
    class Scene;

    /// @brief Component の器。名前、タグ、有効フラグ、Transform、Component の一覧を持つ。
    /// @note  継承させない。ロジックは Component に書く（FW12-ARC-003）。作るのは Scene::CreateObject だけ。
    ///        Component の追加と削除は保留し、Scene のフレームの区切り（FlushPending）でまとめて反映する（ENG-OBJ-004）。
    class GameObject final {
    public:
        /// @brief GameObject を作れるのを Scene だけにするための鍵（Scene::CreateObject を使う）。
        class ConstructionKey final {
            friend class Scene;
            ConstructionKey() = default;
        };

        /// @param scene  持ち主の Scene（借用）
        /// @param handle Scene の中で自分を指す Handle
        /// @param name   名前
        GameObject(ConstructionKey key, Scene& scene, GameObjectHandle handle, std::string name);

        /// @brief 残っている Component を破棄する（OnDestroy は、Scene が破棄の前に呼んでいる）。
        ~GameObject();

        GameObject(const GameObject&) = delete;
        GameObject& operator=(const GameObject&) = delete;

        /// @brief 名前（検索とデバッグ表示に使う。重複してよい）。
        [[nodiscard]] const std::string& GetName() const { return m_name; }
        void SetName(std::string name) { m_name = std::move(name); }

        /// @brief 位置・回転・大きさと親子関係（CPP-CON-004 の非 const 参照を返してよいもの）。
        [[nodiscard]] Transform& GetTransform() { return m_transform; }
        [[nodiscard]] const Transform& GetTransform() const { return m_transform; }

        /// @brief 持ち主の Scene。
        [[nodiscard]] Scene& GetScene() const { return *m_scene; }

        /// @brief Scene の中で自分を指す Handle（フレームをまたいで覚えるときはこれを持つ）。
        [[nodiscard]] GameObjectHandle GetHandle() const { return m_handle; }

        /// @brief 保存と参照に使う ID（Scene::CreateObject が付ける。ファイルから作った物はファイルの ID。Scene の中で重ならない。エンジン化の E2 ①）。
        [[nodiscard]] ObjectId GetId() const { return m_id; }

        /// @brief Scene::Destroy で破棄の予約が済んでいるか。
        /// @note  予約した GameObject の子孫は、フレームの区切りで一緒に破棄されるが、この値は変わらない。
        [[nodiscard]] bool IsPendingDestroy() const { return m_isPendingDestroy; }

        /// @brief 有効・無効を切り替える（Component の SetEnabled と区別するために別の語にする。CPP-VOC-011）。
        ///        無効にすると、子孫も階層の中で無効になる。
        ///        階層の中での有効・無効が切り替わった GameObject の、有効な Component の OnEnable / OnDisable を呼ぶ。
        void SetActive(bool isActive);

        /// @brief 自分の有効フラグ（親の有効・無効は見ない）。
        [[nodiscard]] bool IsActive() const { return m_isActive; }

        /// @brief 自分と祖先がすべて有効か（更新と描画の対象になるか）。
        [[nodiscard]] bool IsActiveInHierarchy() const;

        /// @brief タグを足す。タグの種類は Game 側の enum で決める（TagSet）。
        template <class TTag>
            requires std::is_enum_v<TTag>
        void AddTag(TTag tag) {
            m_tags.Add(tag);
        }

        /// @brief タグを取り除く。
        template <class TTag>
            requires std::is_enum_v<TTag>
        void RemoveTag(TTag tag) {
            m_tags.Remove(tag);
        }

        /// @brief タグを持っているか。
        template <class TTag>
            requires std::is_enum_v<TTag>
        [[nodiscard]] bool HasTag(TTag tag) const {
            return m_tags.Has(tag);
        }

        //============================================================
        // Component
        //============================================================

        /// @brief Component を作って付け、OnAwake を呼ぶ。一覧に入るのは次のフレームの区切りのとき。
        /// @param args T のコンストラクタの引数
        /// @return 付けた Component（この GameObject が持つ）
        template <class T, class... TArgs>
        T& AddComponent(TArgs&&... args);

        /// @brief 型 T の Component。付いているはずのとき用で、無ければアサートで止まる。
        /// @note  Get / Find / Has は、フレームの区切りの前の追加待ちの Component も探す。型が完全に一致するものだけを探す。
        template <class T>
        [[nodiscard]] T& GetComponent();
        template <class T>
        [[nodiscard]] const T& GetComponent() const;

        /// @brief 型 T の Component。無ければ nullptr。
        template <class T>
        [[nodiscard]] T* FindComponent();
        template <class T>
        [[nodiscard]] const T* FindComponent() const;

        /// @brief 型 T の Component が付いているか。
        template <class T>
        [[nodiscard]] bool HasComponent() const;

        /// @brief 付いている Component の一覧の写し（付けた順。追加待ちは後ろに入る）。取り除く予約をしたものも入る。
        /// @return 中のポインタは、次のフレームの区切りまで使える。写しなので、回している間に AddComponent しても壊れない
        /// @note  Get / Find / Has と同じく、追加待ちも入る（ENG-OBJ-004）。
        [[nodiscard]] std::vector<Component*> GetComponents();
        [[nodiscard]] std::vector<const Component*> GetComponents() const;

        /// @brief 型 T の Component を 1 つ取り除く予約をする。無ければ何もしない。
        template <class T>
        void RemoveComponent();

        /// @brief component を取り除く予約をする。フレームの区切りで OnDestroy を呼んで破棄する。
        void RemoveComponent(Component& component);

        /// @brief component の、付いている Component の並び（GetComponents の順）の中の番号（無ければ GetComponents の数）。
        [[nodiscard]] std::size_t FindComponentIndex(const Component& component) const;

        /// @brief component を、付いている Component の並び（GetComponents の順）の index 番目に動かす（エディターの上下と、外した物を元に戻す。エンジン化の E3 ③）。
        /// @note  追加待ちの物は、次のフレームの区切りで一覧に入れた後に動かす。index が数以上なら最後。呼ぶ順（OnUpdate など）は変わらない（作られた順と付けた順の鍵）。
        void MoveComponent(Component& component, std::size_t index);

    private:
        friend class PhysicsSystem;
        friend class Scene;
        friend class Transform;

        //============================================================
        // Scene だけが呼ぶもの
        //============================================================

        // OnStart・FixedUpdate・Update・LateUpdate・コルーチンの再開は、Scene が呼ぶ列（Scene::m_componentLists）で直に回す（DOD-1 の ④。前は、Scene が
        // 全部の GameObject を回し、GameObject が全部の Component を回していた）

        /// @brief 追加待ちの Component を一覧に入れて Scene に登録し、取り除く予約をした Component のコルーチンを壊し、OnDestroy を呼んで登録を解く。
        /// @note  OnDestroy の中で予約された追加と削除は、Scene::FlushPending がもう 1 回これを呼んで反映する。
        void FlushPending();

        /// @brief すべての Component のコルーチンを壊して OnDestroy を呼ぶことを、付けた順の逆に行う（破棄はしない）。2 回目からは何もしない。
        /// @note  Scene は、破棄するすべての GameObject についてこれを先に呼び、その後で DestroyComponents とメモリの解放を行う。
        void NotifyDestroy();

        /// @brief すべての Component を Scene の登録簿から外して、メモリを解放する。コールバックは呼ばない。何度呼んでもよい。
        /// @note  OnDestroy を呼ばずに破棄する Component（Scene を下ろす途中で作られた物）のコルーチンも、メモリを放す前に壊す。
        void DestroyComponents();

        /// @brief 自分と子孫の Component の「動いているか」を今の状態に合わせる（SetActive と親の付け替えの後に呼ぶ）。
        void RefreshRunningStates();

        /// @brief 作った Component を追加待ちに入れ、OnAwake を呼ぶ。
        /// @param renderable    component が IRenderable も継承していれば、その部分（していなければ nullptr）
        /// @param callbackFlags component の型が上書きした毎フレームの関数（GetComponentCallbackFlags。DOD-1 の ④）
        Component& AttachComponent(std::unique_ptr<Component> component, ComponentTypeId typeId, IRenderable* renderable, std::uint8_t callbackFlags);

        /// @brief 型の ID が typeId の Component を、一覧 → 追加待ちの順に探す。
        /// @param shouldSkipPendingDestroy true なら、取り除く予約が済んだものを飛ばす
        [[nodiscard]] Component* FindComponentById(ComponentTypeId typeId, bool shouldSkipPendingDestroy);
        [[nodiscard]] const Component* FindComponentById(ComponentTypeId typeId, bool shouldSkipPendingDestroy) const;

        //============================================================
        // PhysicsSystem と Scene（OnDebugDraw）だけが呼ぶもの
        //============================================================

        /// @brief OnStart が済んで動いている Component それぞれについて、notify(Component&) を呼ぶ（衝突と Trigger のコールバック、OnDebugDraw 用）。
        /// @param notify Component を 1 つ受け取って、コールバックを呼ぶ関数
        /// @note  呼ぶ直前に、動いているかを確かめ直す（呼んだ先で無効にされたものには呼ばない）。
        template <class TNotify>
        void NotifyReadyComponents(TNotify notify);

        Scene* m_scene = nullptr; ///< 借用。持ち主
        GameObjectHandle m_handle;
        ObjectId m_id; ///< 保存と参照に使う ID（Scene が付け、Scene の ID の表と一緒に変える）
        std::string m_name;
        TagSet m_tags;
        Transform m_transform;
        std::vector<std::unique_ptr<Component>> m_components;        ///< 付いている Component の一覧（付けた順。検索、物理のコールバックと OnDebugDraw の配り、破棄が読む。FlushPending でだけ変える）
        std::vector<std::unique_ptr<Component>> m_pendingComponents; ///< 追加待ち
        std::vector<std::pair<Component*, std::size_t>> m_pendingComponentMoves; ///< 追加待ちの Component を、一覧に入れた後に動かす先（MoveComponent。エンジン化の E3 ③）
        bool m_isActive = true;
        bool m_isPendingDestroy = false;
        bool m_hasNotifiedDestroy = false; ///< NotifyDestroy が済んだか（この後の AddComponent は想定しない）
        std::uint64_t m_sequence = 0;      ///< 作られた順の番号（Scene::CreateObject が付ける。1 から。Component を呼ぶ順の鍵の前半分。DOD-1 の ④）
        bool m_isFlushQueued = false;      ///< Component の追加か削除の予約があり、Scene の反映の待ち（Scene::m_flushQueue）にいるか（DOD-1 の ⑤）
        bool m_isListed = false;           ///< Scene の一覧（生成待ちでない方）に入ったか（生成待ちの GameObject は、入ったフレームの区切りの周から反映する。DOD-1 の ⑤）
    };

    template <class T, class... TArgs>
    T& GameObject::AddComponent(TArgs&&... args) {
        static_assert(std::is_base_of_v<Component, T>, "T must derive from Engine::Component.");
        auto component = std::make_unique<T>(std::forward<TArgs>(args)...);
        T& added = *component;
        IRenderable* renderable = nullptr;
        if constexpr (std::is_base_of_v<IRenderable, T>) {
            renderable = &added;
        }
        AttachComponent(std::move(component), ComponentTypeId::Get<T>(), renderable, GetComponentCallbackFlags<T>());
        return added;
    }

    template <class T>
    T& GameObject::GetComponent() {
        T* found = FindComponent<T>();
        ENGINE_ASSERT(found != nullptr, "The component is not attached.");
        return *found;
    }

    template <class T>
    const T& GameObject::GetComponent() const {
        const T* found = FindComponent<T>();
        ENGINE_ASSERT(found != nullptr, "The component is not attached.");
        return *found;
    }

    template <class T>
    T* GameObject::FindComponent() {
        static_assert(std::is_base_of_v<Component, T>, "T must derive from Engine::Component.");
        return static_cast<T*>(FindComponentById(ComponentTypeId::Get<T>(), false));
    }

    template <class T>
    const T* GameObject::FindComponent() const {
        static_assert(std::is_base_of_v<Component, T>, "T must derive from Engine::Component.");
        return static_cast<const T*>(FindComponentById(ComponentTypeId::Get<T>(), false));
    }

    template <class T>
    bool GameObject::HasComponent() const {
        return FindComponent<T>() != nullptr;
    }

    template <class T>
    void GameObject::RemoveComponent() {
        static_assert(std::is_base_of_v<Component, T>, "T must derive from Engine::Component.");
        if (Component* found = FindComponentById(ComponentTypeId::Get<T>(), true)) {
            RemoveComponent(*found);
        }
    }

    template <class TNotify>
    void GameObject::NotifyReadyComponents(TNotify notify) {
        // m_components は FlushPending でしか変わらないので、添字で回せば、呼んだ先の AddComponent に影響されない
        for (std::size_t i = 0; i < m_components.size(); ++i) {
            Component& component = *m_components[i];
            if (component.IsReadyToUpdate()) {
                notify(component);
            }
        }
    }
} // namespace Engine
