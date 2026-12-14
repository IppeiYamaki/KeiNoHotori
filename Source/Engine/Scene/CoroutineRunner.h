#pragma once

#include <cstdint>
#include <vector>

#include "Engine/Scene/Coroutine.h"

namespace Engine {
    class Component;

    /// @brief Component が持つコルーチンの列。始める、再開の段で進める、止める、壊す（Component だけが使う）。
    /// @note  枠を動かしている間（最初の区間、再開の段、枠を壊す間）の Stop は印だけを付け、動かし終えた後に壊す
    ///        （動いている枠を消さないように）。印は根の promise_type にも立てるので、そのコルーチンは次の co_await で必ず止まる。
    ///        動かしている間に始めた物は待ちの列に入れ、後で列に足す（ENG-OBJ-004 と同じ考え）。
    ///        枠は、列から外してから壊す（枠のローカル変数のデストラクタが Start や Stop を呼んでも、列が壊れないように）。
    class CoroutineRunner final {
    public:
        CoroutineRunner();

        /// @brief 残っている枠を全部壊す。
        ~CoroutineRunner();

        CoroutineRunner(const CoroutineRunner&) = delete;
        CoroutineRunner& operator=(const CoroutineRunner&) = delete;

        /// @brief その場で最初の co_await まで動かし、続きがあれば列に入れる。
        /// @param coroutine  始めるコルーチン（空なら何もしない）
        /// @param id         この Scene の中で重ならない番号（0 以外）
        /// @param frameIndex 今のフレームの番号（このフレームの再開の段では動かさない）
        /// @note  最初の区間で終わったときと、その中で止められた（StopAll）ときは、列に入れずに壊す。
        void Start(Coroutine coroutine, std::uint64_t id, std::uint64_t frameIndex);

        /// @brief 再開の段。止まったフレームの番号が frameIndex より前のコルーチンの、いちばん内側の待ちを進め、待ち終えたら再開する。
        /// @param deltaTime         前のフレームからの経過時間（秒。時間の倍率を掛けた値）
        /// @param unscaledDeltaTime 前のフレームからの経過時間（秒。時間の倍率を掛けない値）
        /// @param frameIndex        今のフレームの番号
        /// @param owner             持ち主の Component（動いているかを、コルーチンごとに見直す。途中で無効にされたら、残りは進めない）
        void Resume(float deltaTime, float unscaledDeltaTime, std::uint64_t frameIndex, const Component& owner);

        /// @brief 番号が id のコルーチンを止める（無ければ何もしない）。動かしている最中なら、印だけを付けて後で壊す。
        /// @param id 止めるコルーチンの番号
        void Stop(std::uint64_t id);

        /// @brief 全部のコルーチン（最初の区間を動かしている物も）を止める。動かしている最中なら、印だけを付けて後で壊す。
        void StopAll();

        /// @brief 番号が id のコルーチンが、終わっておらず止めてもいないか。
        /// @param id 問うコルーチンの番号
        [[nodiscard]] bool Has(std::uint64_t id) const;

    private:
        /// @brief 列の 1 つ。
        struct Entry final {
            Coroutine::Handle m_handle;         ///< 根の枠（持つ）
            std::uint64_t m_id = 0;             ///< 番号
            std::uint64_t m_suspendedFrame = 0; ///< 最後に止まったフレームの番号
            bool m_isStopped = false;           ///< 止める印（終わった物にも付ける。後で壊す）
        };

        /// @brief 動かしている深さを、作ってから壊すまで 1 つ増やす（例外で抜けても戻す）。
        class ActiveScope final {
        public:
            explicit ActiveScope(int& depth) : m_depth(depth) { ++m_depth; }
            ~ActiveScope() { --m_depth; }
            ActiveScope(const ActiveScope&) = delete;
            ActiveScope& operator=(const ActiveScope&) = delete;

        private:
            int& m_depth;
        };

        /// @brief 番号が id の、止めていない物（列と待ちの列から探す）。無ければ nullptr。
        template <class TSelf>
        [[nodiscard]] static auto* FindEntryIn(TSelf& self, std::uint64_t id);

        /// @brief 止める印を付ける（根の promise_type にも立てる）。
        static void MarkStopped(Entry& entry);

        /// @brief 止めた物を列から外して壊し、待ちの列の残りを列に足す。動かしている最中は何もしない。
        void DestroyStopped();

        /// @brief 枠を壊す（壊す間も「動かしている」に数える）。
        void DestroyFrames(const std::vector<Coroutine::Handle>& handles);

        std::vector<Entry> m_entries;                     ///< 再開の段で回す列（動かしている最中は、長さと並びを変えない）
        std::vector<Entry> m_startedEntries;              ///< 動かしている最中に始めた物（後で列に足す）
        std::vector<Coroutine::Handle> m_startingHandles; ///< 最初の区間を動かしている物（入れ子もある。StopAll が止める印を立てる）
        int m_activeDepth = 0;                            ///< 今、枠を動かしているか壊している深さ
    };
} // namespace Engine
