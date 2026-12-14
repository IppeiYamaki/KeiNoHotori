#include "Engine/Scene/GameObject.h"

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <utility>

#include "Engine/Scene/Scene.h"

namespace Engine {
    namespace {
        using ComponentList = std::vector<std::unique_ptr<Component>>;

        /// @brief components から、型の ID が typeId の Component を探す。
        [[nodiscard]] Component* FindComponentIn(const ComponentList& components, ComponentTypeId typeId, bool shouldSkipPendingDestroy) {
            for (const std::unique_ptr<Component>& component : components) {
                if (component->GetTypeId() == typeId && !(shouldSkipPendingDestroy && component->IsPendingDestroy())) {
                    return component.get();
                }
            }
            return nullptr;
        }
    } // namespace

    GameObject::GameObject(ConstructionKey, Scene& scene, GameObjectHandle handle, std::string name)
        : m_scene(&scene), m_handle(handle), m_name(std::move(name)), m_transform(*this) {}

    GameObject::~GameObject() { DestroyComponents(); }

    void GameObject::SetActive(bool isActive) {
        if (m_isActive == isActive) {
            return;
        }
        m_isActive = isActive;
        RefreshRunningStates();
    }

    bool GameObject::IsActiveInHierarchy() const {
        for (const Transform* transform = &m_transform; transform != nullptr; transform = transform->FindParent()) {
            if (!transform->GetGameObject().m_isActive) {
                return false;
            }
        }
        return true;
    }

    std::size_t GameObject::FindComponentIndex(const Component& component) const {
        const std::vector<const Component*> components = GetComponents();
        return static_cast<std::size_t>(std::find(components.begin(), components.end(), &component) - components.begin());
    }

    void GameObject::MoveComponent(Component& component, std::size_t index) {
        const auto found = std::find_if(m_components.begin(), m_components.end(), [&component](const std::unique_ptr<Component>& owned) { return owned.get() == &component; });
        if (found == m_components.end()) {
            const bool isPending = std::any_of(m_pendingComponents.begin(), m_pendingComponents.end(), [&component](const std::unique_ptr<Component>& owned) { return owned.get() == &component; });
            if (isPending) {
                m_pendingComponentMoves.emplace_back(&component, index);
            }
            return;
        }
        std::unique_ptr<Component> moved = std::move(*found);
        m_components.erase(found);
        m_components.insert(m_components.begin() + static_cast<std::ptrdiff_t>(std::min(index, m_components.size())), std::move(moved));
    }

    std::vector<Component*> GameObject::GetComponents() {
        std::vector<Component*> components;
        components.reserve(m_components.size() + m_pendingComponents.size());
        for (const std::vector<std::unique_ptr<Component>>* list : { &m_components, &m_pendingComponents }) {
            for (const std::unique_ptr<Component>& component : *list) {
                components.push_back(component.get());
            }
        }
        return components;
    }

    std::vector<const Component*> GameObject::GetComponents() const {
        std::vector<const Component*> components;
        components.reserve(m_components.size() + m_pendingComponents.size());
        for (const std::vector<std::unique_ptr<Component>>* list : { &m_components, &m_pendingComponents }) {
            for (const std::unique_ptr<Component>& component : *list) {
                components.push_back(component.get());
            }
        }
        return components;
    }

    void GameObject::RemoveComponent(Component& component) {
        ENGINE_ASSERT(component.m_gameObject == this, "The component is attached to another GameObject.");
        if (component.m_gameObject != this) {
            return;
        }
        component.m_isPendingDestroy = true;
        m_scene->QueueFlush(*this);
    }

    void GameObject::FlushPending() {
        const std::size_t firstAdded = m_components.size();
        std::move(m_pendingComponents.begin(), m_pendingComponents.end(), std::back_inserter(m_components));
        m_pendingComponents.clear();
        for (std::size_t i = firstAdded; i < m_components.size(); ++i) {
            m_scene->RegisterComponent(*m_components[i]);
        }
        // 追加待ちの間に頼まれた並べ替え（エンジン化の E3 ③）
        for (const auto& [component, index] : std::exchange(m_pendingComponentMoves, {})) {
            MoveComponent(*component, index);
        }

        const auto firstRemoved = std::stable_partition(m_components.begin(), m_components.end(), [](const std::unique_ptr<Component>& component) {
            return !component->m_isPendingDestroy;
        });
        if (firstRemoved == m_components.end()) {
            return;
        }
        // 先に一覧から外してから OnDestroy を呼ぶ（OnDestroy の中の AddComponent や RemoveComponent は次の FlushPending で反映する）
        ComponentList removed(std::make_move_iterator(firstRemoved), std::make_move_iterator(m_components.end()));
        m_components.erase(firstRemoved, m_components.end());
        for (const std::unique_ptr<Component>& component : removed) {
            component->m_isDestroyed = true;
            component->m_isRunning = false;
            // 動いている仕事（コルーチン）を止めてから片付ける。どの Component のメモリも、まだ残っている
            component->DestroyCoroutines();
            component->OnDestroy();
        }
        for (const std::unique_ptr<Component>& component : removed) {
            m_scene->UnregisterComponent(*component);
        }
    }

    void GameObject::NotifyDestroy() {
        if (m_hasNotifiedDestroy) {
            return;
        }
        m_hasNotifiedDestroy = true;
        // 後から付けたものは先に付けたものに頼ることがあるので、付けた順の逆に呼ぶ。
        // 呼ぶ前に m_isDestroyed を立て、この後の SetActive などで OnDisable が届かないようにする
        const auto notify = [](const ComponentList& components) {
            for (std::size_t i = components.size(); i > 0; --i) {
                Component& component = *components[i - 1];
                if (component.m_isDestroyed) {
                    continue;
                }
                component.m_isDestroyed = true;
                component.m_isRunning = false;
                component.DestroyCoroutines();
                component.OnDestroy();
            }
        };
        notify(m_pendingComponents);
        notify(m_components);
    }

    void GameObject::DestroyComponents() {
        // OnDestroy を呼ばずに破棄する物（Scene を下ろす途中で作られた物）も、派生の部分が生きている間にコルーチンを壊す
        // （破棄の印を先に立てるので、その中の StartCoroutine は動かさない）。NotifyDestroy が済んだ物は、もう壊してある
        for (const ComponentList* components : { &m_components, &m_pendingComponents }) {
            for (std::size_t i = 0; i < components->size(); ++i) {
                Component& component = *(*components)[i];
                if (!component.m_isDestroyed) {
                    component.m_isDestroyed = true;
                    component.m_isRunning = false;
                    component.DestroyCoroutines();
                }
            }
        }
        // 一覧にあるものだけが Scene に登録されている（追加待ちのものは登録されていない）
        for (const std::unique_ptr<Component>& component : m_components) {
            m_scene->UnregisterComponent(*component);
        }
        // 先に取り出してから破棄する（Component のデストラクタの中から一覧に触られても壊れないように）
        ComponentList components = std::exchange(m_components, {});
        ComponentList pendingComponents = std::exchange(m_pendingComponents, {});
    }

    void GameObject::RefreshRunningStates() {
        // 呼んだ先で AddComponent されても、足されたものは付けたときに状態が決まっているので、何度確かめてもよい
        for (const ComponentList* components : { &m_components, &m_pendingComponents }) {
            for (std::size_t i = 0; i < components->size(); ++i) {
                (*components)[i]->RefreshRunningState();
            }
        }
        // 呼んだ先で親子が付け替えられてもよいように、子の一覧を写してから回す（付け替えた側も自分で合わせる）
        const std::vector<Transform*> children(m_transform.GetChildren().begin(), m_transform.GetChildren().end());
        for (Transform* child : children) {
            child->GetGameObject().RefreshRunningStates();
        }
    }

    Component& GameObject::AttachComponent(std::unique_ptr<Component> component, ComponentTypeId typeId, IRenderable* renderable, std::uint8_t callbackFlags) {
        ENGINE_ASSERT(!m_hasNotifiedDestroy, "Cannot add a component to a GameObject that is being destroyed.");
        Component& attached = *component;
        attached.m_gameObject = this;
        attached.m_renderable = renderable;
        attached.m_typeId = typeId;
        attached.m_callbackFlags = callbackFlags;
        // 追加のときは OnEnable を呼ばない。状態だけを今に合わせる
        attached.m_isRunning = attached.IsActiveAndEnabled();
        m_pendingComponents.push_back(std::move(component));
        m_scene->QueueFlush(*this);
        attached.OnAwake();
        return attached;
    }

    Component* GameObject::FindComponentById(ComponentTypeId typeId, bool shouldSkipPendingDestroy) {
        Component* found = FindComponentIn(m_components, typeId, shouldSkipPendingDestroy);
        return found != nullptr ? found : FindComponentIn(m_pendingComponents, typeId, shouldSkipPendingDestroy);
    }

    const Component* GameObject::FindComponentById(ComponentTypeId typeId, bool shouldSkipPendingDestroy) const {
        const Component* found = FindComponentIn(m_components, typeId, shouldSkipPendingDestroy);
        return found != nullptr ? found : FindComponentIn(m_pendingComponents, typeId, shouldSkipPendingDestroy);
    }
} // namespace Engine
