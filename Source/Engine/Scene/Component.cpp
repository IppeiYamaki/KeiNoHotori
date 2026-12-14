#include "Engine/Scene/Component.h"

#include <utility>

#include "Engine/Scene/CoroutineRunner.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Physics/ContactTable.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Logger.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Scene/DebugCode.h"
#endif

namespace Engine {
    Component::Component() = default;

    Component::~Component() = default;

    void Component::SetEnabled(bool isEnabled) {
        if (m_isEnabled == isEnabled) {
            return;
        }
        m_isEnabled = isEnabled;
        // 付く前（コンストラクタの中）は、付けるときに状態を決める
        if (m_gameObject != nullptr) {
            RefreshRunningState();
        }
    }

    bool Component::IsActiveAndEnabled() const {
        return !m_isDestroyed && m_isEnabled && m_gameObject != nullptr && m_gameObject->IsActiveInHierarchy();
    }

    Transform& Component::GetTransform() const { return GetGameObject().GetTransform(); }

    Scene& Component::GetScene() const { return GetGameObject().GetScene(); }

    const EngineServices& Component::GetServices() const { return GetScene().GetServices(); }

    const Input& Component::GetInput() const { return GetServices().GetInput(); }

    const InputActions& Component::GetInputActions() const { return GetServices().GetInputActions(); }

    void Component::RefreshRunningState() {
        const bool shouldRun = IsActiveAndEnabled();
        if (shouldRun == m_isRunning) {
            return;
        }
        // 先に状態を変えてから呼ぶ（呼んだ先で入れ子に切り替えられても、二重に呼ばないように）
        m_isRunning = shouldRun;
        if (shouldRun) {
            if (m_hasStarted) {
                RecordReadyStep();
            }
            OnEnable();
        }
        else {
            OnDisable();
        }
    }

    void Component::RecordReadyStep() { m_readyStep = GetScene().m_contacts.GetStepCount(); }

    CoroutineHandle Component::StartCoroutine(Coroutine coroutine) {
        ENGINE_ASSERT(m_gameObject != nullptr, "StartCoroutine can be used after the component is attached (from OnAwake).");
        if (m_gameObject == nullptr) {
            return {};
        }
        if (m_isDestroyed) {
            // 壊した後に枠を持つと、Component より長く生きるので、動かさずに壊す（coroutine のデストラクタ）
            ENGINE_LOG_WARN("StartCoroutine was called after the component was destroyed. The coroutine is not started.");
            return {};
        }
        Scene& scene = GetScene();
        if (m_coroutines == nullptr) {
            m_coroutines = std::make_unique<CoroutineRunner>();
            // 初めてコルーチンを持ったので、Scene の再開の段で回す列に入れてもらう（登録の前なら、登録のときに入る。DOD-1 の ④）
            scene.QueueCoroutineOwner(*this);
        }
        const CoroutineHandle handle(scene.m_sceneId, ++scene.m_lastCoroutineId);
        m_coroutines->Start(std::move(coroutine), handle.m_id, scene.m_frameIndex);
        return handle;
    }

    CoroutineHandle Component::RestartCoroutine(CoroutineHandle& slot, Coroutine coroutine) {
        StopCoroutine(slot);
        slot = StartCoroutine(std::move(coroutine));
        return slot;
    }

    void Component::StopCoroutine(CoroutineHandle handle) {
        if (m_coroutines == nullptr || m_gameObject == nullptr || handle.m_sceneId != GetScene().m_sceneId) {
            return;
        }
        m_coroutines->Stop(handle.m_id);
    }

    void Component::StopAllCoroutines() {
        if (m_coroutines != nullptr) {
            m_coroutines->StopAll();
        }
    }

    bool Component::HasCoroutine(CoroutineHandle handle) const {
        if (m_coroutines == nullptr || m_gameObject == nullptr || handle.m_sceneId != GetScene().m_sceneId) {
            return false;
        }
        return m_coroutines->Has(handle.m_id);
    }

    void Component::ResumeCoroutines(float deltaTime, float unscaledDeltaTime, std::uint64_t frameIndex) {
        if (m_coroutines != nullptr) {
            m_coroutines->Resume(deltaTime, unscaledDeltaTime, frameIndex, *this);
        }
    }

    void Component::DestroyCoroutines() { StopAllCoroutines(); }

#if ENGINE_DEBUG_TOOLS
    bool Component::TryShowDebugGui(IDebugGui& gui) {
        // OnStart で取る参照が空のまま使われないように、OnStart が済んだものにだけ呼ぶ（取り除く予約をしたものは、フレームの区切りで消える）
        if (!m_hasStarted || m_isPendingDestroy) {
            return false;
        }
        OnDebugGui(gui);
        return true;
    }

    bool Component::TryBuildDebugCode(DebugCode& outCode) const {
        // OnDebugGui と同じく、OnStart で取る参照が空のまま使われないように、OnStart が済んだものにだけ呼ぶ
        if (!m_hasStarted || m_isPendingDestroy) {
            return false;
        }
        outCode = BuildDebugCode();
        return true;
    }

    DebugCode Component::BuildDebugCode() const { return {}; }
#endif
} // namespace Engine
