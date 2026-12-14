#include "Engine/Scene/CoroutineRunner.h"

#include <cstddef>
#include <type_traits>
#include <utility>

#include "Engine/Scene/Component.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 枠を再開する（中で投げた例外は呼び手へ抜ける）。
        /// @note  coroutine_handle::resume を直に呼ぶと、MSVC の最適化ありの構成（/O2。/GL /LTCG を足しても同じ）では、例外で抜けたときに、
        ///        同じ範囲の RAII（ActiveScope）のデストラクタが呼ばれないことを確かめた（resume が投げないと見なされるためと思われる。推測）。
        ///        インライン展開しない関数を挟むと、デストラクタが呼ばれる（手元のテストで、Release でも確かめた）。
        __declspec(noinline) void ResumeFrame(std::coroutine_handle<> handle) { handle.resume(); }
    } // namespace

    template <class TSelf>
    auto* CoroutineRunner::FindEntryIn(TSelf& self, std::uint64_t id) {
        using EntryType = std::conditional_t<std::is_const_v<TSelf>, const Entry, Entry>;
        for (auto* entries : { &self.m_entries, &self.m_startedEntries }) {
            for (EntryType& entry : *entries) {
                // 根が done（例外で終わった物）も、終わった扱いにする
                if (entry.m_id == id && !entry.m_isStopped && !entry.m_handle.done()) {
                    return &entry;
                }
            }
        }
        return static_cast<EntryType*>(nullptr);
    }

    CoroutineRunner::CoroutineRunner() = default;

    CoroutineRunner::~CoroutineRunner() {
        ENGINE_ASSERT(m_activeDepth == 0, "CoroutineRunner was destroyed while one of its coroutines was running.");
        // 壊す間に始められた物（枠のローカル変数のデストラクタから）も、無くなるまで壊す
        while (!m_entries.empty() || !m_startedEntries.empty()) {
            std::vector<Coroutine::Handle> handles;
            handles.reserve(m_entries.size() + m_startedEntries.size());
            for (const std::vector<Entry>* entries : { &m_entries, &m_startedEntries }) {
                for (const Entry& entry : *entries) {
                    handles.push_back(entry.m_handle);
                }
            }
            m_entries.clear();
            m_startedEntries.clear();
            DestroyFrames(handles);
        }
    }

    void CoroutineRunner::Start(Coroutine coroutine, std::uint64_t id, std::uint64_t frameIndex) {
        if (!coroutine.m_handle) {
            return;
        }
        // 子として co_await した Coroutine は、co_await の式に枠が移って空になるので、終わった枠はここに来ない
        ENGINE_ASSERT(!coroutine.m_handle.done(), "A finished coroutine cannot be started.");
        if (coroutine.m_handle.done()) {
            return;
        }
        {
            // 最初の区間の中の Stop と Start も、動かしている最中として扱う。投げたら、coroutine のデストラクタが枠を壊す
            const ActiveScope scope(m_activeDepth);
            m_startingHandles.push_back(coroutine.m_handle);
            struct StartingScope final {
                std::vector<Coroutine::Handle>& m_handles;
                ~StartingScope() { m_handles.pop_back(); }
            } startingScope{ m_startingHandles };
            ResumeFrame(coroutine.m_handle);
            // 最初の区間で終わった物と、その中で止められた物は、列に入れずに壊す
            if (coroutine.m_handle.done() || coroutine.m_handle.promise().m_isStopRequested) {
                std::exchange(coroutine.m_handle, {}).destroy();
            }
        }
        if (coroutine.m_handle) {
            // 足すのに失敗して投げても、coroutine が枠を持ったままなので壊れる
            std::vector<Entry>& entries = m_activeDepth > 0 ? m_startedEntries : m_entries;
            entries.push_back(Entry{ coroutine.m_handle, id, frameIndex, false });
            coroutine.m_handle = {};
        }
        // 最初の区間の中で止められた、ほかのコルーチンを壊す
        DestroyStopped();
    }

    void CoroutineRunner::Resume(float deltaTime, float unscaledDeltaTime, std::uint64_t frameIndex, const Component& owner) {
        // 前の段の後に始めた物を列に足す（止まったフレームの番号で、始めたフレームの段では動かない）
        DestroyStopped();
        {
            const ActiveScope scope(m_activeDepth);
            // 動かしている最中は列の長さと並びが変わらない（始めた物は待ちの列、止めた物は印だけ）ので、添字で回して参照を持ってよい
            for (std::size_t i = 0; i < m_entries.size(); ++i) {
                // 途中のコルーチンで持ち主が無効にされたら、残りは進めない（時間も数も進めない）
                if (!owner.IsReadyToUpdate()) {
                    break;
                }
                Entry& entry = m_entries[i];
                if (entry.m_isStopped || entry.m_suspendedFrame >= frameIndex) {
                    continue;
                }
                // いちばん内側（子を待っていれば子）の待ちを進める
                Coroutine::Handle innermost = entry.m_handle;
                while (innermost.promise().m_child) {
                    innermost = innermost.promise().m_child;
                }
                // 例外で抜けた枠（done）と、待ちの物の無い枠は、もう続けられない
                if (innermost.done() || innermost.promise().m_wait == nullptr) {
                    MarkStopped(entry);
                    continue;
                }
                CoroutineWait& wait = *innermost.promise().m_wait;
                wait.Update(deltaTime, unscaledDeltaTime);
                if (!wait.IsDone()) {
                    continue;
                }
                // 待ちの物の Update と IsDone の中で止められたか、持ち主が無効にされたら、再開しない
                if (entry.m_isStopped || !owner.IsReadyToUpdate()) {
                    continue;
                }
                entry.m_suspendedFrame = frameIndex;
                ResumeFrame(innermost);
                if (entry.m_handle.done()) {
                    entry.m_isStopped = true;
                }
            }
        }
        DestroyStopped();
    }

    void CoroutineRunner::Stop(std::uint64_t id) {
        Entry* entry = FindEntryIn(*this, id);
        if (entry == nullptr) {
            return;
        }
        MarkStopped(*entry);
        DestroyStopped();
    }

    void CoroutineRunner::StopAll() {
        for (std::vector<Entry>* entries : { &m_entries, &m_startedEntries }) {
            for (Entry& entry : *entries) {
                MarkStopped(entry);
            }
        }
        for (const Coroutine::Handle handle : m_startingHandles) {
            handle.promise().m_isStopRequested = true;
        }
        DestroyStopped();
    }

    bool CoroutineRunner::Has(std::uint64_t id) const { return FindEntryIn(*this, id) != nullptr; }

    void CoroutineRunner::MarkStopped(Entry& entry) {
        entry.m_isStopped = true;
        // 根に立てると、子の中も含めて、次の co_await で必ず止まる（終わった枠には立てても何も起きない）
        entry.m_handle.promise().m_isStopRequested = true;
    }

    void CoroutineRunner::DestroyStopped() {
        if (m_activeDepth > 0) {
            return;
        }
        // 列から外してから壊す（壊す間に Start されても、待ちの列に入るので、ここで回している列は変わらない）
        std::vector<Coroutine::Handle> doomed;
        std::erase_if(m_entries, [&doomed](const Entry& entry) {
            if (entry.m_isStopped) {
                doomed.push_back(entry.m_handle);
                return true;
            }
            return false;
        });
        for (const Entry& entry : std::exchange(m_startedEntries, {})) {
            if (entry.m_isStopped) {
                doomed.push_back(entry.m_handle);
            }
            else {
                m_entries.push_back(entry);
            }
        }
        DestroyFrames(doomed);
    }

    void CoroutineRunner::DestroyFrames(const std::vector<Coroutine::Handle>& handles) {
        const ActiveScope scope(m_activeDepth);
        for (const Coroutine::Handle handle : handles) {
            // 根を壊すと、待っている子の枠も、co_await の式の待ち（ChildAwaiter）と一緒に壊れる
            handle.destroy();
        }
    }
} // namespace Engine
