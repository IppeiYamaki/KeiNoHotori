#pragma once

// コルーチンの型（Coroutine）、止める鍵（CoroutineHandle）、待ちの物（CoroutineWait とその派生）。
// - 待ちの物は小さく、co_await の式の中で一緒に使うので、派生も 1 つのヘッダに置く（CPP-HDR-005 から外れる理由）。
// - promise_type、get_return_object、initial_suspend、final_suspend、await_transform、await_ready、await_suspend、await_resume、
//   return_void、unhandled_exception は、C++ の言語が決めた名前なので、Hub の命名の規範（CPP-NAM）の形にできない。

#include <coroutine>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace Engine {
    class Component;
    class CoroutineRunner;

    /// @brief 秒で待つ物と Tween の終わりの幅（長さに掛ける）。float の経過時間を足していったずれで、1 フレーム遅れないようにする。
    inline constexpr double kCoroutineSecondsTolerance = 1e-6;

    /// @brief co_await で待てる物（待ちの物）の基底。Coroutine の中で co_await すると、再開の段が毎フレーム Update と IsDone を呼ぶ。
    /// @note  時間は再開の段が渡すので、待ちの物は Time を読まない。待つ間は、co_await の式の一時オブジェクト（か、コルーチンの
    ///        ローカル変数）として、コルーチンの枠の中に生きている。終わった待ちの物をもう一度 co_await しても待たない（使い回さない）。
    ///        co_await の値を返す待ちの物は、GetResult() を持つ（WaitForNextFrame と同じ形）。
    class CoroutineWait {
    public:
        virtual ~CoroutineWait() = default;

        /// @brief 再開の段で、1 フレームに 1 回呼ばれる（待ち始めたフレームの段と、Component が動いていない間は呼ばれない）。
        /// @param deltaTime         前のフレームからの経過時間（秒。時間の倍率を掛けた値）
        /// @param unscaledDeltaTime 前のフレームからの経過時間（秒。時間の倍率を掛けない値）
        virtual void Update(float deltaTime, float unscaledDeltaTime) = 0;

        /// @brief 待ち終えたか。co_await の時（true なら止まらずに続ける）と、Update の後に呼ばれる。
        [[nodiscard]] virtual bool IsDone() const = 0;

    protected:
        CoroutineWait() = default;
        CoroutineWait(const CoroutineWait&) = default;
        CoroutineWait& operator=(const CoroutineWait&) = default;
    };

    /// @brief コルーチンの関数の戻り値。Component のメンバ関数を、これを返す関数にして、中で待ちの物を co_await する。
    /// @note  作った時点では止まっていて、Component::StartCoroutine か、ほかのコルーチンの中の co_await で始まる。捨てると何もせずに壊れる
    ///        （[[nodiscard]] で呼び忘れを知らせる）。ムーブだけができる。
    ///        co_await できるのは、const でない CoroutineWait の派生と、右辺値の Coroutine（子のコルーチン。その場で始め、終わるまで待つ）だけ。
    ///        子を co_await すると、子の枠の持ち主は co_await の式に移る（元の Coroutine は空になる）。co_yield は無い。
    ///        止めた（StopCoroutine、StopAllCoroutines）コルーチンは、次の co_await で必ず止まる（すぐ満たされる待ちと子でも止まり、
    ///        その co_await の後へは進まない。子の中で止めたときは、子が終わっても親へ戻らない）。
    ///        中で投げた例外は、呼び手（StartCoroutine か再開の段）へ投げ直す（Update の中で投げたのと同じ扱い）。子の中で投げた例外は、
    ///        親の try / catch では受けられず、呼び手へ抜ける。
    class [[nodiscard]] Coroutine final {
    public:
        struct promise_type;
        using Handle = std::coroutine_handle<promise_type>;

        /// @brief 持っている枠を壊す（始めていなくても、待っている途中でも）。
        ~Coroutine();

        /// @brief 枠の持ち主を移す（other は空になる）。
        Coroutine(Coroutine&& other) noexcept;
        Coroutine& operator=(Coroutine&& other) noexcept;
        Coroutine(const Coroutine&) = delete;
        Coroutine& operator=(const Coroutine&) = delete;

    private:
        friend class CoroutineRunner;

        struct FinalAwaiter;
        struct ChildAwaiter;
        template <class TWait>
        struct WaitAwaiter;

        explicit Coroutine(Handle handle) : m_handle(handle) {}

        Handle m_handle; ///< 持っている枠（ムーブした後と、runner か co_await の式に渡した後は空）
    };

    /// @brief 終わったときに、待っている親（子として co_await されたとき）へ移る。親がいないか、止められていれば、再開した所（runner）へ戻る。
    struct Coroutine::FinalAwaiter final {
        [[nodiscard]] bool await_ready() const noexcept { return false; }
        [[nodiscard]] std::coroutine_handle<> await_suspend(Handle handle) const noexcept;
        void await_resume() const noexcept {}
    };

    /// @brief 子のコルーチンを co_await したときの待ち。子の枠を持ち、その場で子を始め、子が終わると親が続く。
    /// @note  co_await の式の一時オブジェクトとして親の枠の中に生きるので、親の枠を壊すと、子の枠も先に壊れる。
    struct Coroutine::ChildAwaiter final {
        /// @param child         子（枠の持ち主を移す）
        /// @param parentPromise co_await した親の promise_type（止められているかを見る）
        ChildAwaiter(Coroutine child, promise_type* parentPromise) noexcept : m_child(std::move(child)), m_parentPromise(parentPromise) {}

        /// @brief 親の m_child がまだ自分の子を指していれば空にする（例外で抜けたときに、壊した子を指したまま残さない）。
        ~ChildAwaiter();

        ChildAwaiter(const ChildAwaiter&) = delete;
        ChildAwaiter& operator=(const ChildAwaiter&) = delete;
        ChildAwaiter(ChildAwaiter&&) = delete;
        ChildAwaiter& operator=(ChildAwaiter&&) = delete;

        [[nodiscard]] bool await_ready() const noexcept;
        [[nodiscard]] std::coroutine_handle<> await_suspend(Handle parent) noexcept;
        void await_resume() noexcept;

        Coroutine m_child;                       ///< 子の枠の持ち主
        promise_type* m_parentPromise = nullptr; ///< 借用
        Handle m_parent;                         ///< 止まったときに覚える
    };

    /// @brief コルーチンの枠が持つ値と、C++ のコルーチンの決まりの関数。
    struct Coroutine::promise_type final {
        CoroutineWait* m_wait = nullptr; ///< 今待っている物（借用。子を待っている間と動いている間は nullptr）
        Handle m_child;                  ///< 待っている子（待っていなければ空）
        Handle m_parent;                 ///< 自分を待っている親（根なら空）
        bool m_isStopRequested = false;  ///< 止められたか（根にだけ立てる。runner の Stop と StopAll が立てる）

        /// @brief 根（自分か、親をたどった先）が止められたか。
        [[nodiscard]] bool IsStopRequested() const noexcept;

        [[nodiscard]] Coroutine get_return_object() noexcept { return Coroutine(Handle::from_promise(*this)); }
        [[nodiscard]] std::suspend_always initial_suspend() const noexcept { return {}; }
        [[nodiscard]] FinalAwaiter final_suspend() const noexcept { return {}; }
        void return_void() const noexcept {}
        void unhandled_exception() const { throw; }

        /// @brief 待ちの物（const でない CoroutineWait の派生。右辺値でも左辺値でもよい）を co_await する。
        template <class TWait>
            requires(std::is_base_of_v<CoroutineWait, std::remove_cvref_t<TWait>> && !std::is_const_v<std::remove_reference_t<TWait>>)
        [[nodiscard]] WaitAwaiter<std::remove_reference_t<TWait>> await_transform(TWait&& wait) noexcept {
            return WaitAwaiter<std::remove_reference_t<TWait>>{ wait, this };
        }

        /// @brief 子のコルーチンを co_await する（子の枠の持ち主を co_await の式に移し、終わるまで待つ）。
        [[nodiscard]] ChildAwaiter await_transform(Coroutine&& child) noexcept { return ChildAwaiter(std::move(child), this); }

        /// @brief ほかの物は co_await できない（コンパイルを止める）。
        template <class T>
        void await_transform(T&&) const {
            static_assert(!std::is_same_v<T, T>, "Only non-const waits derived from Engine::CoroutineWait and Engine::Coroutine rvalues (use std::move) can be co_awaited in Engine::Coroutine.");
        }
    };

    /// @brief 待ちの物を co_await したときの待ち。止まる間、待ちの物を promise_type に覚えさせる。
    /// @note  待ちの物が GetResult() を持てば、その値が co_await の値になる。止められていれば、待ちが満たされていても止まる。
    template <class TWait>
    struct Coroutine::WaitAwaiter final {
        TWait& m_wait;                     ///< 借用（co_await の式の一時オブジェクトか、コルーチンのローカル変数）
        promise_type* m_promise = nullptr; ///< 借用（co_await したコルーチンの promise_type）

        [[nodiscard]] bool await_ready() const {
            if (m_promise->IsStopRequested()) {
                return false;
            }
            // IsDone（WaitUntil の条件など）の中で止められたときも止まる
            return m_wait.IsDone() && !m_promise->IsStopRequested();
        }

        void await_suspend([[maybe_unused]] Handle handle) noexcept { m_promise->m_wait = &m_wait; }

        auto await_resume() {
            m_promise->m_wait = nullptr;
            if constexpr (requires(TWait& wait) { wait.GetResult(); }) {
                return m_wait.GetResult();
            }
        }
    };

    /// @brief StartCoroutine が返す、コルーチンを止める・有無を問うための鍵（値）。既定は空（どのコルーチンも指さない）。
    /// @note  番号は Scene の中で重ならず、Scene の番号も持つので、ほかの Component と前の Scene のコルーチンは指さない。
    class CoroutineHandle final {
    public:
        /// @brief どのコルーチンも指さない鍵。
        constexpr CoroutineHandle() = default;

        [[nodiscard]] constexpr bool operator==(const CoroutineHandle& rhs) const = default;

    private:
        friend class Component;

        constexpr CoroutineHandle(std::uint32_t sceneId, std::uint64_t id) : m_sceneId(sceneId), m_id(id) {}

        std::uint32_t m_sceneId = 0; ///< 0 はどの Scene でもない
        std::uint64_t m_id = 0;      ///< 0 はどのコルーチンでもない
    };

    //============================================================
    // 待ちの物
    //============================================================

    /// @brief 時間の倍率を掛けた時間で待つ（倍率 0 の間は進まない）。
    class WaitForSeconds final : public CoroutineWait {
    public:
        /// @param seconds 待つ時間（秒。0 以下なら待たない。NaN と ±inf はアサートで止め、Release では待たない）
        explicit WaitForSeconds(float seconds);

        void Update(float deltaTime, float unscaledDeltaTime) override;
        [[nodiscard]] bool IsDone() const override;

    private:
        double m_seconds = 0.0;
        double m_elapsedSeconds = 0.0;
    };

    /// @brief 時間の倍率を掛けない時間で待つ（倍率 0 の間も進む。ポーズの中の UI など）。
    /// @note  再開の段が渡す、倍率を掛けない経過時間の合計で待つ（実時間の時計ではない。Time は 1 フレームを 0.1 秒までに収めるので、
    ///        処理落ちやブレークポイントの後は、実時間より遅れて終わる）。
    class WaitForSecondsRealtime final : public CoroutineWait {
    public:
        /// @param seconds 待つ時間（秒。0 以下なら待たない。NaN と ±inf はアサートで止め、Release では待たない）
        explicit WaitForSecondsRealtime(float seconds);

        void Update(float deltaTime, float unscaledDeltaTime) override;
        [[nodiscard]] bool IsDone() const override;

    private:
        double m_seconds = 0.0;
        double m_elapsedSeconds = 0.0;
    };

    /// @brief Component が動いているフレームを数えて待つ（1 で次のフレーム）。
    class WaitForFrames final : public CoroutineWait {
    public:
        /// @param frameCount 待つフレームの数（0 以下なら待たない）
        explicit WaitForFrames(int frameCount) : m_remainingFrames(frameCount) {}

        void Update(float deltaTime, float unscaledDeltaTime) override;
        [[nodiscard]] bool IsDone() const override { return m_remainingFrames <= 0; }

    private:
        int m_remainingFrames = 0;
    };

    /// @brief 次のフレームまで待ち、そのフレームの経過時間（秒。時間の倍率を掛けた値）を co_await の値にする。
    /// @note  時間で動かすループに使う（`elapsed += co_await Engine::WaitForNextFrame();`）。
    class WaitForNextFrame final : public CoroutineWait {
    public:
        void Update(float deltaTime, float unscaledDeltaTime) override;
        [[nodiscard]] bool IsDone() const override { return m_isDone; }

        /// @brief co_await の値（再開したフレームの、時間の倍率を掛けた経過時間（秒））。
        [[nodiscard]] float GetResult() const { return m_deltaTime; }

    private:
        float m_deltaTime = 0.0f;
        bool m_isDone = false;
    };

    /// @brief 次のフレームまで待ち、そのフレームの経過時間（秒。時間の倍率を掛けない値）を co_await の値にする。
    class WaitForNextFrameRealtime final : public CoroutineWait {
    public:
        void Update(float deltaTime, float unscaledDeltaTime) override;
        [[nodiscard]] bool IsDone() const override { return m_isDone; }

        /// @brief co_await の値（再開したフレームの、時間の倍率を掛けない経過時間（秒））。
        [[nodiscard]] float GetResult() const { return m_unscaledDeltaTime; }

    private:
        float m_unscaledDeltaTime = 0.0f;
        bool m_isDone = false;
    };

    /// @brief 条件が true になるまで待つ（co_await の時と、再開の段ごとに 1 回ずつ条件を見る。初めから true なら待たない）。
    /// @note  条件の関数は const で呼べる物（mutable でないラムダ）にする。ほかの物を見るときは、Handle を捕まえて、見るたびに解決する（ENG-OBJ-002）。
    template <class TPredicate>
    class WaitUntil final : public CoroutineWait {
        static_assert(std::is_invocable_r_v<bool, const TPredicate&>, "The predicate of WaitUntil must be callable as const and return bool.");

    public:
        /// @param predicate 待ち終える条件
        explicit WaitUntil(TPredicate predicate) : m_predicate(std::move(predicate)) {}

        void Update([[maybe_unused]] float deltaTime, [[maybe_unused]] float unscaledDeltaTime) override {}
        [[nodiscard]] bool IsDone() const override { return static_cast<bool>(m_predicate()); }

    private:
        TPredicate m_predicate;
    };

    /// @brief 条件が true の間だけ待つ（co_await の時と、再開の段ごとに 1 回ずつ条件を見る。初めから false なら待たない）。
    /// @note  条件の関数の決まりは WaitUntil と同じ。
    template <class TPredicate>
    class WaitWhile final : public CoroutineWait {
        static_assert(std::is_invocable_r_v<bool, const TPredicate&>, "The predicate of WaitWhile must be callable as const and return bool.");

    public:
        /// @param predicate 待ち続ける条件
        explicit WaitWhile(TPredicate predicate) : m_predicate(std::move(predicate)) {}

        void Update([[maybe_unused]] float deltaTime, [[maybe_unused]] float unscaledDeltaTime) override {}
        [[nodiscard]] bool IsDone() const override { return !static_cast<bool>(m_predicate()); }

    private:
        TPredicate m_predicate;
    };
} // namespace Engine
