#include "Engine/Graphics/Resources/AssetPreloadTracker.h"

#include <algorithm>

#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 呼んだのが、持ち手の状態を作ったスレッド（主）か。
        [[nodiscard]] bool IsOnOwnerThread(const PreloadState& state) { return std::this_thread::get_id() == state.m_ownerThread; }
    } // namespace

    void PreloadState::Complete(Item& item, bool isFailed) {
        if (item.m_isDone) {
            return;
        }
        item.m_isDone = true;
        item.m_isFailed = isFailed;
        ++m_completedCount;
        m_failedCount += isFailed ? 1u : 0u;
    }

    void PreloadState::OnModelTextureArrived(std::size_t itemIndex, std::shared_ptr<Texture> texture) {
        Item& item = m_items[itemIndex];
        if (texture != nullptr) {
            item.m_modelTextures.push_back(std::move(texture));
        }
        if (item.m_pendingTextureCount > 0) {
            --item.m_pendingTextureCount;
        }
        CompleteModelIfReady(itemIndex);
    }

    void PreloadState::CompleteModelIfReady(std::size_t itemIndex) {
        Item& item = m_items[itemIndex];
        if (item.m_isMeshDone && item.m_pendingTextureCount == 0) {
            Complete(item, item.m_mesh == nullptr);
        }
    }

    PreloadProgress PreloadHandle::GetProgress() const {
        if (m_state == nullptr) {
            return {};
        }
        ENGINE_ASSERT(IsOnOwnerThread(*m_state), "PreloadHandle::GetProgress is called from a thread other than the main thread.");
        const std::uint32_t total = static_cast<std::uint32_t>(m_state->m_items.size());
        // 取り消したら、待っている側が止まらないように、済んだ数を頼んだ数にする
        return PreloadProgress{ m_state->m_isCancelled ? total : m_state->m_completedCount, total };
    }

    bool PreloadHandle::IsComplete() const {
        if (m_state == nullptr) {
            return true;
        }
        ENGINE_ASSERT(IsOnOwnerThread(*m_state), "PreloadHandle::IsComplete is called from a thread other than the main thread.");
        return m_state->IsFinished();
    }

    bool PreloadHandle::IsCancelled() const {
        if (m_state == nullptr) {
            return false;
        }
        ENGINE_ASSERT(IsOnOwnerThread(*m_state), "PreloadHandle::IsCancelled is called from a thread other than the main thread.");
        return m_state->m_isCancelled;
    }

    std::uint32_t PreloadHandle::GetFailedCount() const {
        if (m_state == nullptr) {
            return 0;
        }
        ENGINE_ASSERT(IsOnOwnerThread(*m_state), "PreloadHandle::GetFailedCount is called from a thread other than the main thread.");
        return m_state->m_failedCount;
    }

    void PreloadHandle::Cancel() {
        if (m_state == nullptr) {
            return;
        }
        ENGINE_ASSERT(IsOnOwnerThread(*m_state), "PreloadHandle::Cancel is called from a thread other than the main thread.");
        if (m_state->m_isCancelled) {
            return;
        }
        m_state->m_isCancelled = true;
        // 持っている資産を手放す（ほかに使われていない物は、ここで解放される。主のスレッドなので、Texture と Mesh の遅延解放は今と同じ）。
        // まだ始めていない仕事は、次の AssetManager::Update が取り消しの印を立てる
        for (PreloadState::Item& item : m_state->m_items) {
            item.m_texture.reset();
            item.m_mesh.reset();
            item.m_motion.reset();
            item.m_sound.reset();
            item.m_modelTextures.clear();
        }
    }

    AssetPreloadTracker::AssetPreloadTracker() = default;

    AssetPreloadTracker::~AssetPreloadTracker() = default;

    std::optional<AssetPreloadTracker::NewJob> AssetPreloadTracker::AddWaiter(AssetLoadKind kind, const std::filesystem::path& key, std::filesystem::path relative,
        Waiter waiter, TextureColorSpace textureColorSpace) {
        // 同じ種類と鍵の仕事が待っていれば、待ち手を足すだけ（1 つの仕事を分け合う）。ただし、取り消しの印が立った仕事（待ち手がいなくなった物）は
        // 分け合わない（働き手が「取り消した」で返し、足した待ち手が済まなくなる）。新しい仕事を作り、鍵の対応を新しい方に替える（古い方の結果は捨てる）
        if (const auto found = m_jobIds.find({ kind, key, textureColorSpace }); found != m_jobIds.end()) {
            Job& pending = m_jobs.at(found->second);
            if (!pending.m_cancelFlag->load(std::memory_order_relaxed)) {
                pending.m_waiters.push_back(std::move(waiter));
                return std::nullopt;
            }
            m_jobIds.erase(found);
        }
        const std::uint64_t id = m_nextJobId++;
        std::shared_ptr<std::atomic<bool>> cancelFlag = std::make_shared<std::atomic<bool>>(false);
        Job job{ kind, textureColorSpace, key, std::move(relative), cancelFlag, {} };
        job.m_waiters.push_back(std::move(waiter));
        m_jobIds.emplace(std::make_tuple(kind, key, textureColorSpace), id);
        m_jobs.emplace(id, std::move(job));
        return NewJob{ id, std::move(cancelFlag) };
    }

    void AssetPreloadTracker::CancelAbandonedJobs() {
        for (auto& [id, job] : m_jobs) {
            std::erase_if(job.m_waiters, [](const Waiter& waiter) {
                const std::shared_ptr<PreloadState> state = waiter.m_state.lock();
                return state == nullptr || state->m_isCancelled;
            });
            if (job.m_waiters.empty()) {
                job.m_cancelFlag->store(true, std::memory_order_relaxed);
            }
        }
    }

    std::optional<AssetPreloadTracker::TakenJob> AssetPreloadTracker::TakeJob(std::uint64_t id) {
        const auto found = m_jobs.find(id);
        if (found == m_jobs.end()) {
            return std::nullopt; // 仕事の覚えが無い
        }
        Job job = std::move(found->second);
        m_jobs.erase(found);
        // 鍵の対応は、この仕事を指しているときだけ消す（取り消しの印が立った後に同じ物を頼むと、AddWaiter が新しい仕事に替えてある）
        if (const auto mapped = m_jobIds.find({ job.m_kind, job.m_key, job.m_textureColorSpace }); mapped != m_jobIds.end() && mapped->second == id) {
            m_jobIds.erase(mapped);
        }
        TakenJob taken{ job.m_kind, job.m_textureColorSpace, std::move(job.m_key), std::move(job.m_relative), {} };
        // 生きている待ち手（持ち手を全部手放した状態と、取り消した状態は数えない）
        for (const Waiter& waiter : job.m_waiters) {
            if (std::shared_ptr<PreloadState> state = waiter.m_state.lock(); state != nullptr && !state->m_isCancelled) {
                taken.m_liveWaiters.push_back(LiveWaiter{ std::move(state), waiter.m_itemIndex, waiter.m_isModelTexture });
            }
        }
        return taken;
    }

    void AssetPreloadTracker::CancelAllJobs() {
        for (auto& [id, job] : m_jobs) {
            job.m_cancelFlag->store(true, std::memory_order_relaxed);
        }
    }

    void AssetPreloadTracker::Clear() {
        m_jobs.clear();
        m_jobIds.clear();
        m_watchedStates.clear();
    }

    void AssetPreloadTracker::Watch(const std::shared_ptr<PreloadState>& state) {
        // 頼みが 0 の持ち手は見張らない（済んだときの Info「Preloaded 0 assets」を出さない。8e のレビュー B2）
        if (state != nullptr && !state->m_items.empty()) {
            m_watchedStates.push_back(state);
        }
    }

    std::vector<std::shared_ptr<PreloadState>> AssetPreloadTracker::TakeFinishedStates() {
        std::vector<std::shared_ptr<PreloadState>> finishedStates;
        std::erase_if(m_watchedStates, [&finishedStates](const std::weak_ptr<PreloadState>& weakState) {
            std::shared_ptr<PreloadState> state = weakState.lock();
            if (state == nullptr) {
                return true; // 持ち手を全部手放した（済む前でも、Info は出さない）
            }
            if (!state->IsFinished()) {
                return false;
            }
            if (!state->m_isCancelled) {
                finishedStates.push_back(std::move(state));
            }
            return true;
        });
        return finishedStates;
    }
} // namespace Engine
