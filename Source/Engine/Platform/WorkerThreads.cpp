#include "Engine/Platform/WorkerThreads.h"

#include <format>
#include <utility>

#include <Windows.h>

#include "Engine/Platform/CrashLog.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    WorkerThreads::~WorkerThreads() { Finalize(); }

    bool WorkerThreads::Initialize(std::uint32_t threadCount, const wchar_t* namePrefix, WorkerThreadHooks hooks) {
        if (!m_threads.empty()) {
            return true;
        }
        ENGINE_ASSERT(namePrefix != nullptr, "namePrefix is null.");
        m_namePrefix = namePrefix;
        // ワーカーを作る前に入れる（ワーカーは読むだけ。Finalize の join の後に空にする）
        m_hooks = std::move(hooks);
        m_jobs.clear();
        m_runningCount = 0;
        m_threads.reserve(threadCount);
        for (std::uint32_t index = 0; index < threadCount; ++index) {
            // std::jthread は、関数の最初の引数に stop_token を渡す（Finalize の request_stop で立つ）
            m_threads.emplace_back([this, index](std::stop_token stopToken) { RunWorker(std::move(stopToken), index); });
        }
        return true;
    }

    void WorkerThreads::Finalize() {
        if (m_threads.empty()) {
            m_jobs.clear();
            m_hooks = WorkerThreadHooks{}; // 0 本でも、口が捕まえた物を残さない（8e のレビュー T7）
            return;
        }
        WaitAll();
        for (std::jthread& thread : m_threads) {
            thread.request_stop();
        }
        m_jobAvailable.notify_all();
        m_threads.clear(); // jthread のデストラクタが join する（終わりの口は、各ワーカーが抜ける前に呼んである）
        m_jobs.clear();
        m_runningCount = 0;
        m_hooks = WorkerThreadHooks{};
    }

    void WorkerThreads::Run(std::function<void()> job) {
        ENGINE_ASSERT(job != nullptr, "job is null.");
        if (m_threads.empty()) {
            job(); // ワーカーが無い（Initialize していないか、数 0）。その場で行う
            return;
        }
        {
            const std::lock_guard<std::mutex> lock(m_mutex);
            m_jobs.push_back(std::move(job));
        }
        m_jobAvailable.notify_one();
    }

    void WorkerThreads::WaitAll() {
        if (m_threads.empty()) {
            return;
        }
        std::unique_lock<std::mutex> lock(m_mutex);
        m_allDone.wait(lock, [this] { return m_jobs.empty() && m_runningCount == 0; });
    }

    void WorkerThreads::RunWorker(std::stop_token stopToken, std::uint32_t index) {
        // デバッガーのスレッドの一覧と PIX のタイムラインに出る名前（Windows 10 1607 から）
        (void)::SetThreadDescription(::GetCurrentThread(), std::format(L"{} {}", m_namePrefix, index).c_str());
        // 落ちたときの 1 行の std::terminate の口（MSVC ではスレッドごと。9e4b のレビュー）
        InstallCrashLogForCurrentThread();
        // 始めの口（このスレッドで使う物を、最初の仕事の前に作る。8e の ②）
        if (m_hooks.m_onStart) {
            m_hooks.m_onStart(index);
        }
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                // 仕事が来るか、止める印が立つまで待つ（止める印が立っても、残っている仕事は全部行ってから抜ける）
                m_jobAvailable.wait(lock, stopToken, [this] { return !m_jobs.empty(); });
                if (m_jobs.empty()) {
                    break; // 止める印が立ち、仕事も無い
                }
                job = std::move(m_jobs.front());
                m_jobs.pop_front();
                ++m_runningCount;
            }
            job();
            {
                const std::lock_guard<std::mutex> lock(m_mutex);
                --m_runningCount;
                if (m_jobs.empty() && m_runningCount == 0) {
                    m_allDone.notify_all();
                }
            }
        }
        // 終わりの口（始めの口で作った物を、作ったこのスレッドで手放す。8e の ②）
        if (m_hooks.m_onStop) {
            m_hooks.m_onStop(index);
        }
    }
} // namespace Engine
