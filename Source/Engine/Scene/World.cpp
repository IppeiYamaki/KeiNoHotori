#include "Engine/Scene/World.h"

#include <chrono>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Scene/Physics/PhysicsSystem.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/SceneManager.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 作ってから壊すまでの CPU の時間（ms）を、渡した値に足す（WorldTimings の区切り。例外で抜けても足す）。
        class MillisecondsScope final {
        public:
            explicit MillisecondsScope(double& total) : m_total(total), m_start(std::chrono::steady_clock::now()) {}
            ~MillisecondsScope() { m_total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_start).count(); }

            MillisecondsScope(const MillisecondsScope&) = delete;
            MillisecondsScope& operator=(const MillisecondsScope&) = delete;

        private:
            double& m_total; ///< 借用。足す先
            std::chrono::steady_clock::time_point m_start;
        };
    } // namespace

    World::World() = default;

    World::~World() { Finalize(); }

    void World::Initialize(const EngineServices& services, float fixedDeltaTime, int maxFixedSteps) {
        if (m_sceneManager != nullptr) {
            return;
        }
        ENGINE_ASSERT(fixedDeltaTime > 0.0f && maxFixedSteps > 0, "fixedDeltaTime and maxFixedSteps must be positive.");
        m_services.emplace(services);
        m_fixedDeltaTime = fixedDeltaTime;
        m_maxFixedSteps = maxFixedSteps;
        m_fixedAccumulator = 0.0f;
        m_physics = std::make_unique<PhysicsSystem>();
        m_sceneManager = std::make_unique<SceneManager>();
    }

    void World::Finalize() {
        if (m_sceneManager != nullptr) {
            m_sceneManager->UnloadAll();
            m_sceneManager.reset();
        }
        m_physics.reset();
        m_services.reset();
    }

    void World::ApplyPendingSceneChange() {
        if (m_sceneManager == nullptr || !m_sceneManager->Apply(*this, *m_services, m_nextSceneId)) {
            return;
        }
        ++m_nextSceneId;
        m_fixedAccumulator = 0.0f;
        // 読み込みはフレームの区切りとして扱う（OnLoad で作ったものを、このフレームから動かして描く）
        if (Scene* scene = m_sceneManager->FindCurrent()) {
            scene->FlushPending();
        }
    }

    void World::NewFrame() {
        m_timings = WorldTimings{};
        if (Scene* scene = m_sceneManager != nullptr ? m_sceneManager->FindCurrent() : nullptr) {
            scene->NewFrame();
        }
    }

    void World::Update(float deltaTime, float unscaledDeltaTime) {
        Scene* scene = m_sceneManager != nullptr ? m_sceneManager->FindCurrent() : nullptr;
        if (scene == nullptr) {
            return;
        }
        // OnStart を FixedUpdate より先に呼ぶ（最初の FixedUpdate の前に OnStart が済んでいるように）
        {
            const MillisecondsScope timing(m_timings.m_startMilliseconds);
            scene->StartIfNeeded();
        }

        m_fixedAccumulator += deltaTime;
        int stepCount = 0;
        while (m_fixedAccumulator >= m_fixedDeltaTime && stepCount < m_maxFixedSteps) {
            // FixedUpdate で決めた速度などを、同じ固定ステップの物理で使う
            {
                const MillisecondsScope timing(m_timings.m_fixedUpdateMilliseconds);
                scene->FixedUpdate(m_fixedDeltaTime);
            }
            {
                const MillisecondsScope timing(m_timings.m_physicsMilliseconds);
                m_physics->Step(*scene, m_fixedDeltaTime);
            }
            m_fixedAccumulator -= m_fixedDeltaTime;
            ++stepCount;
            ++m_timings.m_fixedStepCount;
        }
        // 最大の回数で追いつけなかった分は捨てる（処理落ちのときに次のフレームの回数が増え続けないように）
        if (m_fixedAccumulator >= m_fixedDeltaTime) {
            m_fixedAccumulator = 0.0f;
        }

        {
            const MillisecondsScope timing(m_timings.m_updateMilliseconds);
            scene->Update(deltaTime);
        }
        // コルーチンで動かした物を、LateUpdate（カメラの追従など）が見る
        {
            const MillisecondsScope timing(m_timings.m_coroutineMilliseconds);
            scene->ResumeCoroutines(deltaTime, unscaledDeltaTime);
        }
        {
            const MillisecondsScope timing(m_timings.m_lateUpdateMilliseconds);
            scene->LateUpdate(deltaTime);
        }
        const MillisecondsScope timing(m_timings.m_flushMilliseconds);
        scene->FlushPending();
    }

    void World::StartPending() {
        Scene* scene = m_sceneManager != nullptr ? m_sceneManager->FindCurrent() : nullptr;
        if (scene == nullptr) {
            return;
        }
        {
            const MillisecondsScope timing(m_timings.m_startMilliseconds);
            scene->StartIfNeeded();
        }
        const MillisecondsScope timing(m_timings.m_flushMilliseconds);
        scene->FlushPending();
    }

    void World::CollectRender(RenderFrame& frame) {
        const MillisecondsScope timing(m_timings.m_collectMilliseconds);
        Scene* scene = m_sceneManager != nullptr ? m_sceneManager->FindCurrent() : nullptr;
        if (scene == nullptr) {
            frame.m_mainView = RenderView{};
            frame.m_light = LightData{};
            frame.m_punctualLights.clear(); // 点光源とスポットの列は LightData の外にある（9e5a）。前の Scene の光を残さない
            return;
        }
        scene->CollectRender(frame);
    }

    SceneManager& World::GetSceneManager() {
        ENGINE_ASSERT(m_sceneManager != nullptr, "World is not initialized.");
        return *m_sceneManager;
    }

    const SceneManager& World::GetSceneManager() const {
        ENGINE_ASSERT(m_sceneManager != nullptr, "World is not initialized.");
        return *m_sceneManager;
    }

    PhysicsSystem& World::GetPhysics() {
        ENGINE_ASSERT(m_physics != nullptr, "World is not initialized.");
        return *m_physics;
    }

    const PhysicsSystem& World::GetPhysics() const {
        ENGINE_ASSERT(m_physics != nullptr, "World is not initialized.");
        return *m_physics;
    }
} // namespace Engine
