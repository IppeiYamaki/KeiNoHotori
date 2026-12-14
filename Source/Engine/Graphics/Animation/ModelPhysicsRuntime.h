#pragma once

#include <memory>
#include <string>

namespace Engine {
    /// @brief 揺れもの（PMX の剛体とジョイント）に使う物理エンジン Jolt Physics の、プロセスに 1 回の準備。
    ///        Application が 1 つ持ち（AssetManager の後、World の前に作り、World の後に壊す）、EngineServices で Animator に貸す（読むだけ）。
    /// @note  Initialize は、Jolt の版と JPH_ の定義の確かめ（VerifyJoltVersionID）、メモリの割り当ての登録、Jolt の Trace（Warn にする）と
    ///        AssertFailed（JPH_ENABLE_ASSERTS の構成だけ。Error にして止めない）を Logger へつなぐこと、Factory を作ること、型の登録をする。
    ///        Finalize は逆の順に外す（メモリの割り当ての登録は、Jolt に外す口が無いので残す）。
    ///        Jolt のこの準備は Jolt の中の static（Factory::sInstance など）なので、1 つのプロセスで同時に初期化できるのは 1 つだけ。
    ///        このクラス自身は static な状態を持たない（FW12-ARC-006。Jolt の中の static は、手を加えずに取り込んだライブラリの中身）。
    ///        Animator は、物理の世界（ModelPhysicsWorld）を作るときに GetServices() からこれを取り、IsInitialized で準備の有無を見る
    ///        （Jolt の Factory::sInstance を見て判断しない。初期化の順が暗黙になるため）。
    ///        Jolt を include するのは .cpp だけ（pimpl）。
    class ModelPhysicsRuntime final {
    public:
        ModelPhysicsRuntime();
        ~ModelPhysicsRuntime(); ///< Finalize を呼ぶ
        ModelPhysicsRuntime(const ModelPhysicsRuntime&) = delete;
        ModelPhysicsRuntime& operator=(const ModelPhysicsRuntime&) = delete;

        /// @brief Jolt を使えるようにする（初期化済みなら何もせずに true）。
        /// @return 成功したら true。Jolt の版か JPH_ の定義がライブラリと合わないとき、ほかの物が Jolt をもう準備してあるとき
        ///         （Factory::sInstance がある。2 つ目の ModelPhysicsRuntime など）は、Error を出して false（Jolt の準備には触らない）
        /// @note  失敗しても Application は止めない（揺れものはゲームに無くても動く部品のため。Animator は Error を 1 回出して揺らさない）。
        [[nodiscard]] bool Initialize();

        /// @brief Initialize で準備したものを逆の順に外す。何度呼んでもよい（初期化していなければ何もしない）。
        /// @note  Jolt の物（ModelPhysicsWorld）を全部壊してから呼ぶ。
        void Finalize();

        /// @brief Initialize が成功し、まだ Finalize していないか。
        [[nodiscard]] bool IsInitialized() const { return m_impl != nullptr; }

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl; ///< 初期化している間だけある（Jolt の前の Trace と AssertFailed、Factory）
    };

    /// @brief 取り込んだ Jolt Physics の版の文字（"5.6.0" の形。エディターの「この版について」が出す。エンジン化の E0b）。
    [[nodiscard]] std::string GetJoltPhysicsVersionText();
} // namespace Engine
