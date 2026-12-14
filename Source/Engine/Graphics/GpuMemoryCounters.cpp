#include "Engine/Graphics/GpuMemoryCounters.h"

#include <format>
#include <utility>

namespace Engine {
    namespace {
        /// @brief peak を value まで上げる（下げない）。
        void RaisePeak(std::atomic<std::uint64_t>& peak, std::uint64_t value) {
            std::uint64_t current = peak.load(std::memory_order_relaxed);
            while (current < value && !peak.compare_exchange_weak(current, value, std::memory_order_relaxed)) {
            }
        }

        /// @brief value から amount を引く（0 より下にしない）。
        void SubtractSaturated(std::atomic<std::uint64_t>& value, std::uint64_t amount) {
            std::uint64_t current = value.load(std::memory_order_relaxed);
            while (!value.compare_exchange_weak(current, current >= amount ? current - amount : 0, std::memory_order_relaxed)) {
            }
        }

        /// @brief 見張り（IUnknown だけの COM の物）。作った時に足し、参照が 0 になった時に引いて消える。
        class GpuMemoryTag final : public IUnknown {
        public:
            GpuMemoryTag(std::shared_ptr<GpuMemoryCounters> counters, GpuMemoryCategory category, GpuMemoryPool pool, std::uint64_t bytes)
                : m_counters(std::move(counters)), m_category(category), m_pool(pool), m_bytes(bytes) {
                m_counters->Add(m_category, m_pool, m_bytes);
            }
            GpuMemoryTag(const GpuMemoryTag&) = delete;
            GpuMemoryTag& operator=(const GpuMemoryTag&) = delete;

            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
                if (object == nullptr) {
                    return E_POINTER;
                }
                if (riid == __uuidof(IUnknown)) {
                    *object = static_cast<IUnknown*>(this);
                    AddRef();
                    return S_OK;
                }
                *object = nullptr;
                return E_NOINTERFACE;
            }
            ULONG STDMETHODCALLTYPE AddRef() override { return m_refCount.fetch_add(1, std::memory_order_relaxed) + 1; }
            ULONG STDMETHODCALLTYPE Release() override {
                const ULONG count = m_refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
                if (count == 0) {
                    delete this;
                }
                return count;
            }

            [[nodiscard]] std::uint64_t GetBytes() const { return m_bytes; }

        private:
            ~GpuMemoryTag() { m_counters->Remove(m_category, m_pool, m_bytes); }

            std::shared_ptr<GpuMemoryCounters> m_counters;
            GpuMemoryCategory m_category;
            GpuMemoryPool m_pool;
            std::uint64_t m_bytes;
            std::atomic<ULONG> m_refCount{ 1 };
        };
    } // namespace

    GpuMemoryAmount GpuMemorySnapshot::GetCategoryTotal(GpuMemoryCategory category) const {
        GpuMemoryAmount total;
        for (const GpuMemoryAmount& amount : m_categories[static_cast<std::size_t>(category)]) {
            total.m_bytes += amount.m_bytes;
            total.m_count += amount.m_count;
            total.m_peakBytes += amount.m_peakBytes;
        }
        return total;
    }

    void GpuMemoryCounters::Add(GpuMemoryCategory category, GpuMemoryPool pool, std::uint64_t bytes) {
        Cell& cell = m_cells[static_cast<std::size_t>(category)][static_cast<std::size_t>(pool)];
        Cell& total = m_totals[static_cast<std::size_t>(pool)];
        RaisePeak(cell.m_peakBytes, cell.m_bytes.fetch_add(bytes, std::memory_order_relaxed) + bytes);
        cell.m_count.fetch_add(1, std::memory_order_relaxed);
        RaisePeak(total.m_peakBytes, total.m_bytes.fetch_add(bytes, std::memory_order_relaxed) + bytes);
        total.m_count.fetch_add(1, std::memory_order_relaxed);
    }

    void GpuMemoryCounters::Remove(GpuMemoryCategory category, GpuMemoryPool pool, std::uint64_t bytes) {
        Cell& cell = m_cells[static_cast<std::size_t>(category)][static_cast<std::size_t>(pool)];
        Cell& total = m_totals[static_cast<std::size_t>(pool)];
        SubtractSaturated(cell.m_bytes, bytes);
        SubtractSaturated(cell.m_count, 1);
        SubtractSaturated(total.m_bytes, bytes);
        SubtractSaturated(total.m_count, 1);
    }

    GpuMemorySnapshot GpuMemoryCounters::TakeSnapshot() const {
        GpuMemorySnapshot snapshot;
        const auto read = [](const Cell& cell) {
            return GpuMemoryAmount{ cell.m_bytes.load(std::memory_order_relaxed), cell.m_count.load(std::memory_order_relaxed),
                cell.m_peakBytes.load(std::memory_order_relaxed) };
        };
        for (std::size_t category = 0; category < kGpuMemoryCategoryCount; ++category) {
            for (std::size_t pool = 0; pool < kGpuMemoryPoolCount; ++pool) {
                snapshot.m_categories[category][pool] = read(m_cells[category][pool]);
            }
        }
        for (std::size_t pool = 0; pool < kGpuMemoryPoolCount; ++pool) {
            snapshot.m_totals[pool] = read(m_totals[pool]);
        }
        return snapshot;
    }

    void GpuMemoryCounters::ResetPeaks() {
        for (auto& row : m_cells) {
            for (Cell& cell : row) {
                cell.m_peakBytes.store(cell.m_bytes.load(std::memory_order_relaxed), std::memory_order_relaxed);
            }
        }
        for (Cell& cell : m_totals) {
            cell.m_peakBytes.store(cell.m_bytes.load(std::memory_order_relaxed), std::memory_order_relaxed);
        }
    }

    const std::shared_ptr<GpuMemoryCounters>& GetGpuMemoryCounters() {
        static const std::shared_ptr<GpuMemoryCounters> counters = std::make_shared<GpuMemoryCounters>();
        return counters;
    }

    Microsoft::WRL::ComPtr<IUnknown> CreateGpuMemoryTag(std::shared_ptr<GpuMemoryCounters> counters, GpuMemoryCategory category, GpuMemoryPool pool,
        std::uint64_t bytes) {
        Microsoft::WRL::ComPtr<IUnknown> tag;
        if (counters) {
            tag.Attach(new GpuMemoryTag(std::move(counters), category, pool, bytes)); // 作った時の参照 1 を ComPtr が持つ
        }
        return tag;
    }

    std::uint64_t GetGpuMemoryTagBytes(IUnknown* tag) { return tag != nullptr ? static_cast<const GpuMemoryTag*>(tag)->GetBytes() : 0; }

    GpuMemoryGap EvaluateGpuMemoryGap(std::optional<std::uint64_t> osUsageBytes, std::uint64_t estimateBytes) {
        if (!osUsageBytes) {
            return GpuMemoryGap::OsUnavailable;
        }
        return estimateBytes > *osUsageBytes ? GpuMemoryGap::EstimateExceedsOs : GpuMemoryGap::Consistent;
    }

    std::string FormatGpuMemoryMegabytes(std::uint64_t bytes) { return std::format("{:.1f} MB", static_cast<double>(bytes) / (1024.0 * 1024.0)); }

    std::string FormatGpuMemoryLogLine(std::string_view when, const GpuMemorySnapshot& snapshot, const DeferredReleaseStats& deferred, const VideoMemoryInfo& videoMemory) {
        const GpuMemoryAmount& local = snapshot.m_totals[static_cast<std::size_t>(GpuMemoryPool::Local)];
        const GpuMemoryAmount& nonLocal = snapshot.m_totals[static_cast<std::size_t>(GpuMemoryPool::NonLocal)];
        std::string line = std::format("VRAM [{}] estimate local={} nonlocal={} count={} deferred={}/{} os=", when, local.m_bytes, nonLocal.m_bytes, local.m_count + nonLocal.m_count,
            deferred.m_count, deferred.m_bytes);
        if (videoMemory.m_isAvailable) {
            line += std::format("{}/{},{}/{}", videoMemory.m_local.m_currentUsage, videoMemory.m_local.m_budget, videoMemory.m_nonLocal.m_currentUsage, videoMemory.m_nonLocal.m_budget);
        } else {
            line += "none";
        }
        return line;
    }
} // namespace Engine
