#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Engine {
    /// @brief ワーカーのスレッドの始めと終わりに、そのスレッドの上で呼ぶ口（WorkerThreads::Initialize の 3 つ目。8e の ②）。空の口は呼ばない。
    struct WorkerThreadHooks final {
        std::function<void(std::uint32_t index)> m_onStart; ///< 最初の仕事を取る前に 1 回（そのスレッドで使う物を作る。例: 裏読みの働き手の COM（MTA）と WIC の工場と Media Foundation の解き手）
        std::function<void(std::uint32_t index)> m_onStop;  ///< 止まるときに 1 回（最後の仕事の後。m_onStart で作った物を、作ったスレッドで手放す）
    };

    /// @brief 持続するワーカーのスレッドの束（自作。7d の ③）。渡した仕事を空いているワーカーが 1 つずつ行い、全部終わるまで待てる。
    /// @note  RenderSystem が、記録の束（影の束）を主と並べて記録するのに使う（主が場面の束を記録している間に、ワーカーが影の束を記録する）。裏読みの働き手
    ///        （AssetLoadWorker。1 本。始めと終わりの口で COM と WIC の工場と Media Foundation の解き手を持つ。8e の ②、8g）も使う。毎フレーム
    ///        スレッドを作らず、Initialize で作って Finalize で止める（std::jthread。stop_token で抜ける）。仕事は std::function（小さいラムダは確保しない）で、
    ///        渡した順に空いているワーカーが取る。例外は使わない（Engine のほかと同じ。仕事の中の誤りは Logger と ENGINE_ASSERT）。
    ///        Run と WaitAll は主から呼ぶ（ワーカーの仕事の中から Run を呼ぶと、WaitAll が待つ数に入る。Finalize は WaitAll の後）。
    ///        外部のライブラリは使わない（Jolt の JobSystemThreadPool は ThirdParty の物で、Graphics より下の層から依存できない）。
    class WorkerThreads final {
    public:
        WorkerThreads() = default;
        ~WorkerThreads(); ///< Finalize を呼ぶ（CPP-OWN-004）
        WorkerThreads(const WorkerThreads&) = delete;
        WorkerThreads& operator=(const WorkerThreads&) = delete;

        /// @brief ワーカーを作る。作成済みなら何もせず true。
        /// @param threadCount ワーカーの数（0 なら作らず、Run は呼んだスレッドでその場で行う）
        /// @param namePrefix  スレッドの名前の頭（デバッガーと PIX で見分ける。"FW12 Worker" なら "FW12 Worker 0"、"FW12 Worker 1" …。借用）
        /// @param hooks       スレッドの始めと終わりの口（省けば何もしない。8e の ②。ワーカーが 0 本なら呼ばない）
        /// @return 作れたら true（作れなければ Error を出して false）
        [[nodiscard]] bool Initialize(std::uint32_t threadCount, const wchar_t* namePrefix, WorkerThreadHooks hooks = {});

        /// @brief 残っている仕事を待ってから、ワーカーを止めて手放す。何度呼んでもよい。
        void Finalize();

        /// @brief 仕事を 1 つ渡す（戻るのを待たない。ワーカーが無ければ、その場で行う）。
        void Run(std::function<void()> job);

        /// @brief Run で渡した仕事が全部終わるまで、呼んだスレッドを止めて待つ（ワーカーが無ければ、すぐに戻る）。
        void WaitAll();

        /// @brief ワーカーの数（Initialize で渡した数）。
        [[nodiscard]] std::uint32_t GetThreadCount() const { return static_cast<std::uint32_t>(m_threads.size()); }

    private:
        /// @brief ワーカーの本体（仕事を待って行う。stop_token が立ち、仕事が無くなったら抜ける）。
        void RunWorker(std::stop_token stopToken, std::uint32_t index);

        std::vector<std::jthread> m_threads;
        std::mutex m_mutex;                         ///< 列と数の鍵
        std::condition_variable_any m_jobAvailable; ///< 仕事が来た（か、止める）ことをワーカーに知らせる
        std::condition_variable m_allDone;          ///< 仕事が全部終わったことを WaitAll に知らせる
        std::deque<std::function<void()>> m_jobs;   ///< まだ取られていない仕事（渡した順）
        std::uint32_t m_runningCount = 0;           ///< 取られて行っている途中の仕事の数
        std::wstring m_namePrefix;                  ///< スレッドの名前の頭
        WorkerThreadHooks m_hooks;                  ///< スレッドの始めと終わりの口（Initialize で受け、ワーカーが読むだけ。Finalize の join の後に空にする）
    };
} // namespace Engine
