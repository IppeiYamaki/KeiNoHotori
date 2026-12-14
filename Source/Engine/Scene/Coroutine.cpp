#include "Engine/Scene/Coroutine.h"

#include <cmath>

#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 待つ秒を確かめて受ける（NaN と ±inf はアサートで止め、待たない 0 にする）。
        [[nodiscard]] double AcceptSeconds(float seconds) {
            ENGINE_ASSERT(std::isfinite(seconds), "The seconds to wait must be finite.");
            return std::isfinite(seconds) ? static_cast<double>(seconds) : 0.0;
        }

        /// @brief 経過時間が、待つ秒に届いたか（float の経過時間を足したずれの分だけ、少し手前で終える）。
        [[nodiscard]] bool HasElapsed(double elapsedSeconds, double seconds) { return elapsedSeconds >= seconds - seconds * kCoroutineSecondsTolerance; }
    } // namespace

    //============================================================
    // Coroutine
    //============================================================

    Coroutine::~Coroutine() {
        if (m_handle) {
            m_handle.destroy();
        }
    }

    Coroutine::Coroutine(Coroutine&& other) noexcept : m_handle(std::exchange(other.m_handle, {})) {}

    Coroutine& Coroutine::operator=(Coroutine&& other) noexcept {
        if (this != &other) {
            if (m_handle) {
                m_handle.destroy();
            }
            m_handle = std::exchange(other.m_handle, {});
        }
        return *this;
    }

    bool Coroutine::promise_type::IsStopRequested() const noexcept {
        const promise_type* root = this;
        while (root->m_parent) {
            root = &root->m_parent.promise();
        }
        return root->m_isStopRequested;
    }

    std::coroutine_handle<> Coroutine::FinalAwaiter::await_suspend(Handle handle) const noexcept {
        const Handle parent = handle.promise().m_parent;
        // 止められていれば親へ戻らない（親は子を待ったまま止まり、runner が根から壊す）
        if (parent && !handle.promise().IsStopRequested()) {
            return parent;
        }
        return std::noop_coroutine();
    }

    Coroutine::ChildAwaiter::~ChildAwaiter() {
        if (m_parent && m_parent.promise().m_child == m_child.m_handle) {
            m_parent.promise().m_child = {};
        }
    }

    bool Coroutine::ChildAwaiter::await_ready() const noexcept {
        // 止められていれば必ず止まる（子を始めない）
        if (m_parentPromise->IsStopRequested()) {
            return false;
        }
        return !m_child.m_handle || m_child.m_handle.done();
    }

    std::coroutine_handle<> Coroutine::ChildAwaiter::await_suspend(Handle parent) noexcept {
        if (m_parentPromise->IsStopRequested()) {
            return std::noop_coroutine();
        }
        m_parent = parent;
        m_child.m_handle.promise().m_parent = parent;
        parent.promise().m_child = m_child.m_handle;
        // その場で子を始める（子が最初の co_await で止まれば、再開した所へ戻る。すぐ終われば、FinalAwaiter で親が続く）
        return m_child.m_handle;
    }

    void Coroutine::ChildAwaiter::await_resume() noexcept {
        if (m_parent) {
            m_parent.promise().m_child = {};
        }
    }

    //============================================================
    // 待ちの物
    //============================================================

    WaitForSeconds::WaitForSeconds(float seconds) : m_seconds(AcceptSeconds(seconds)) {}

    void WaitForSeconds::Update(float deltaTime, [[maybe_unused]] float unscaledDeltaTime) { m_elapsedSeconds += deltaTime; }

    bool WaitForSeconds::IsDone() const { return HasElapsed(m_elapsedSeconds, m_seconds); }

    WaitForSecondsRealtime::WaitForSecondsRealtime(float seconds) : m_seconds(AcceptSeconds(seconds)) {}

    void WaitForSecondsRealtime::Update([[maybe_unused]] float deltaTime, float unscaledDeltaTime) { m_elapsedSeconds += unscaledDeltaTime; }

    bool WaitForSecondsRealtime::IsDone() const { return HasElapsed(m_elapsedSeconds, m_seconds); }

    void WaitForFrames::Update([[maybe_unused]] float deltaTime, [[maybe_unused]] float unscaledDeltaTime) { --m_remainingFrames; }

    void WaitForNextFrame::Update(float deltaTime, [[maybe_unused]] float unscaledDeltaTime) {
        m_deltaTime = deltaTime;
        m_isDone = true;
    }

    void WaitForNextFrameRealtime::Update([[maybe_unused]] float deltaTime, float unscaledDeltaTime) {
        m_unscaledDeltaTime = unscaledDeltaTime;
        m_isDone = true;
    }
} // namespace Engine
