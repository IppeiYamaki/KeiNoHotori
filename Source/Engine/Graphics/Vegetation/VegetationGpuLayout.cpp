#include "Engine/Graphics/Vegetation/VegetationGpuLayout.h"

#include <algorithm>
#include <bit>
#include <cstddef>

namespace Engine {
    std::uint32_t ComputeVegetationInstanceCapacity(std::uint32_t count) {
        static_assert(std::has_single_bit(VegetationInstanceTable::kMaxInstances) && std::has_single_bit(kVegetationMinInstanceCapacity), "the capacities must be powers of two.");
        const std::uint32_t clamped = std::clamp(count, kVegetationMinInstanceCapacity, VegetationInstanceTable::kMaxInstances);
        return std::bit_ceil(clamped);
    }

    std::vector<VegetationInstanceRange> CoalesceVegetationInstanceRanges(std::span<const VegetationInstanceRange> ranges, std::uint32_t maxRangeCount) {
        const std::size_t maxCount = std::max<std::size_t>(maxRangeCount, 1);
        if (ranges.size() <= maxCount) {
            return { ranges.begin(), ranges.end() };
        }
        // 隣どうしの間（次の頭 − 今の終わり）を、狭い順に「まとめる」と決める（同じ広さは番号の小さい方から）。まとめる数は、範囲の数 − 残す数
        struct Gap final {
            std::uint32_t m_size = 0;
            std::size_t m_index = 0; ///< 間の前の範囲の番号
        };
        std::vector<Gap> gaps(ranges.size() - 1);
        for (std::size_t i = 0; i + 1 < ranges.size(); ++i) {
            gaps[i] = { ranges[i + 1].m_first - (ranges[i].m_first + ranges[i].m_count), i };
        }
        const std::size_t mergeCount = ranges.size() - maxCount;
        std::sort(gaps.begin(), gaps.end(), [](const Gap& lhs, const Gap& rhs) { return lhs.m_size != rhs.m_size ? lhs.m_size < rhs.m_size : lhs.m_index < rhs.m_index; });
        std::vector<bool> isMergedWithNext(ranges.size() - 1, false);
        for (std::size_t i = 0; i < mergeCount; ++i) {
            isMergedWithNext[gaps[i].m_index] = true;
        }
        std::vector<VegetationInstanceRange> merged;
        merged.reserve(maxCount);
        VegetationInstanceRange current = ranges.front();
        for (std::size_t i = 0; i + 1 < ranges.size(); ++i) {
            const VegetationInstanceRange& next = ranges[i + 1];
            if (isMergedWithNext[i]) {
                current.m_count = next.m_first + next.m_count - current.m_first;
                continue;
            }
            merged.push_back(current);
            current = next;
        }
        merged.push_back(current);
        return merged;
    }

    std::uint64_t ComputeVegetationUploadBytes(std::span<const VegetationInstanceRange> ranges, std::uint64_t alignment) {
        const std::uint64_t boundary = std::max<std::uint64_t>(alignment, 1);
        std::uint64_t total = 0;
        for (const VegetationInstanceRange& range : ranges) {
            const std::uint64_t bytes = static_cast<std::uint64_t>(range.m_count) * sizeof(VegetationInstance);
            total += (bytes + boundary - 1) / boundary * boundary;
        }
        return total;
    }
} // namespace Engine
