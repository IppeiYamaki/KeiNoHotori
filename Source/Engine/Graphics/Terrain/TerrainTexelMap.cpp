#include "Engine/Graphics/Terrain/TerrainTexelMap.h"

#include <algorithm>
#include <format>
#include <utility>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 四角の画素の数。
        [[nodiscard]] std::uint64_t GetArea(const TerrainTexelRect& rect) { return static_cast<std::uint64_t>(rect.m_width) * rect.m_height; }

        /// @brief value を alignment（2 のべき乗）の倍数に切り上げる。
        [[nodiscard]] constexpr std::uint64_t AlignUp(std::uint64_t value, std::uint64_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }

        /// @brief 2 つの四角を包む四角。
        [[nodiscard]] TerrainTexelRect Unite(const TerrainTexelRect& lhs, const TerrainTexelRect& rhs) {
            const std::uint32_t left = std::min(lhs.m_x, rhs.m_x);
            const std::uint32_t top = std::min(lhs.m_y, rhs.m_y);
            const std::uint32_t right = std::max(lhs.m_x + lhs.m_width, rhs.m_x + rhs.m_width);
            const std::uint32_t bottom = std::max(lhs.m_y + lhs.m_height, rhs.m_y + rhs.m_height);
            return { left, top, right - left, bottom - top };
        }
    } // namespace

    std::optional<TerrainTexelMap> TerrainTexelMap::TryCreate(std::uint32_t width, std::uint32_t height, TerrainTexel fill) {
        if (width == 0 || height == 0 || width > kMaxSize || height > kMaxSize) {
            ENGINE_LOG_ERROR(std::format("failed: terrain texel map size {} x {} is out of range (1 to {} on each axis).", width, height, kMaxSize));
            return std::nullopt;
        }
        TerrainTexelMap map;
        map.m_width = width;
        map.m_height = height;
        map.m_texels.assign(static_cast<std::size_t>(width) * height, fill);
        map.MarkAllDirty();
        return map;
    }

    TerrainTexel TerrainTexelMap::GetTexel(std::uint32_t x, std::uint32_t y) const {
        ENGINE_ASSERT(x < m_width && y < m_height, "Terrain texel index is out of range.");
        const std::uint32_t clampedX = std::min(x, m_width - 1);
        const std::uint32_t clampedY = std::min(y, m_height - 1);
        return m_texels[static_cast<std::size_t>(clampedY) * m_width + clampedX];
    }

    bool TerrainTexelMap::IsInside(const TerrainTexelRect& rect) const {
        // 足し算があふれないように、残りの幅と高さで比べる
        return rect.m_width > 0 && rect.m_height > 0 && rect.m_x < m_width && rect.m_y < m_height && rect.m_width <= m_width - rect.m_x &&
               rect.m_height <= m_height - rect.m_y;
    }

    bool TerrainTexelMap::Write(const TerrainTexelRect& rect, std::span<const TerrainTexel> texels) {
        if (!IsInside(rect)) {
            ENGINE_LOG_ERROR(std::format("failed: terrain texel rect (x {}, y {}, {} x {}) is empty or outside the map ({} x {}).", rect.m_x, rect.m_y, rect.m_width,
                rect.m_height, m_width, m_height));
            return false;
        }
        if (texels.size() != GetArea(rect)) {
            ENGINE_LOG_ERROR(std::format("failed: terrain texel count {} does not match the rect ({} x {}).", texels.size(), rect.m_width, rect.m_height));
            return false;
        }
        WriteTexels(rect, texels.data(), false);
        return true;
    }

    bool TerrainTexelMap::Fill(const TerrainTexelRect& rect, TerrainTexel texel) {
        if (!IsInside(rect)) {
            ENGINE_LOG_ERROR(std::format("failed: terrain texel rect (x {}, y {}, {} x {}) is empty or outside the map ({} x {}).", rect.m_x, rect.m_y, rect.m_width,
                rect.m_height, m_width, m_height));
            return false;
        }
        WriteTexels(rect, &texel, true);
        return true;
    }

    void TerrainTexelMap::WriteTexels(const TerrainTexelRect& rect, const TerrainTexel* texels, bool isSingle) {
        // 写しながら、前と値が変わった画素を包む四角（rect の中の位置）を数える
        std::uint32_t minColumn = rect.m_width;
        std::uint32_t maxColumn = 0;
        std::uint32_t minRow = rect.m_height;
        std::uint32_t maxRow = 0;
        for (std::uint32_t row = 0; row < rect.m_height; ++row) {
            TerrainTexel* destination = m_texels.data() + static_cast<std::size_t>(rect.m_y + row) * m_width + rect.m_x;
            const TerrainTexel* source = isSingle ? texels : texels + static_cast<std::size_t>(row) * rect.m_width;
            for (std::uint32_t column = 0; column < rect.m_width; ++column) {
                const TerrainTexel value = isSingle ? *source : source[column];
                if (destination[column] == value) {
                    continue;
                }
                destination[column] = value;
                minColumn = std::min(minColumn, column);
                maxColumn = std::max(maxColumn, column);
                minRow = std::min(minRow, row);
                maxRow = std::max(maxRow, row);
            }
        }
        if (minColumn > maxColumn) {
            return; // 変わった画素が無い
        }
        AddDirtyRect({ rect.m_x + minColumn, rect.m_y + minRow, maxColumn - minColumn + 1, maxRow - minRow + 1 });
    }

    void TerrainTexelMap::MarkAllDirty() { m_dirtyRects.assign(1, TerrainTexelRect{ 0, 0, m_width, m_height }); }

    bool TerrainTexelMap::MarkDirty(const TerrainTexelRect& rect) {
        if (!IsInside(rect)) {
            ENGINE_LOG_ERROR(std::format("failed: terrain texel rect (x {}, y {}, {} x {}) is empty or outside the map ({} x {}).", rect.m_x, rect.m_y, rect.m_width,
                rect.m_height, m_width, m_height));
            return false;
        }
        AddDirtyRect(rect);
        return true;
    }

    void TerrainTexelMap::AddDirtyRect(TerrainTexelRect rect) {
        // 包む四角の画素の数が、2 つの画素の数の和以下の相手を、1 つにまとめる（まとめた四角で、残りの相手を見直す）
        bool isMerged = true;
        while (isMerged) {
            isMerged = false;
            for (std::size_t index = 0; index < m_dirtyRects.size(); ++index) {
                const TerrainTexelRect bounds = Unite(m_dirtyRects[index], rect);
                if (GetArea(bounds) <= GetArea(m_dirtyRects[index]) + GetArea(rect)) {
                    rect = bounds;
                    m_dirtyRects.erase(m_dirtyRects.begin() + static_cast<std::ptrdiff_t>(index));
                    isMerged = true;
                    break;
                }
            }
        }
        m_dirtyRects.push_back(rect);
        if (m_dirtyRects.size() > kMaxDirtyRects) {
            TerrainTexelRect bounds = m_dirtyRects.front();
            for (const TerrainTexelRect& other : m_dirtyRects) {
                bounds = Unite(bounds, other);
            }
            m_dirtyRects.assign(1, bounds);
        }
    }

    std::vector<TerrainTexelRect> TerrainTexelMap::TakeDirtyRects() {
        std::vector<TerrainTexelRect> rects = std::move(m_dirtyRects);
        m_dirtyRects.clear();
        std::sort(rects.begin(), rects.end(),
            [](const TerrainTexelRect& lhs, const TerrainTexelRect& rhs) { return lhs.m_y != rhs.m_y ? lhs.m_y < rhs.m_y : lhs.m_x < rhs.m_x; });
        return rects;
    }

    std::uint64_t ComputeTerrainTexelUploadBytes(const TerrainTexelRect& rect) {
        if (rect.m_width == 0 || rect.m_height == 0) {
            return 0;
        }
        const std::uint64_t rowPitch = AlignUp(static_cast<std::uint64_t>(rect.m_width) * sizeof(TerrainTexel), kTerrainTexelUploadRowAlignment);
        return AlignUp(rowPitch * rect.m_height, kTerrainTexelUploadPlacementAlignment);
    }

    TerrainTexelUploadPlan PlanTerrainTexelUploads(std::span<const TerrainTexelRect> dirtyRects, std::uint64_t budgetBytes) {
        TerrainTexelUploadPlan plan;
        bool isDeferring = false;
        for (const TerrainTexelRect& rect : dirtyRects) {
            if (rect.m_width == 0 || rect.m_height == 0) {
                continue; // 空の四角は、写す物が無い
            }
            const std::uint64_t remaining = budgetBytes - plan.m_uploadBytes;
            if (!isDeferring && ComputeTerrainTexelUploadBytes(rect) <= remaining) {
                plan.m_uploads.push_back(rect);
                plan.m_uploadBytes += ComputeTerrainTexelUploadBytes(rect);
                continue;
            }
            if (!isDeferring) {
                // 丸ごとは入らない: 上から入る行だけを写す（置き場所の境界の切り上げの分を引いてから、行の間隔で割る）
                isDeferring = true;
                const std::uint64_t rowPitch = AlignUp(static_cast<std::uint64_t>(rect.m_width) * sizeof(TerrainTexel), kTerrainTexelUploadRowAlignment);
                const std::uint64_t usable = remaining - remaining % kTerrainTexelUploadPlacementAlignment;
                const auto rowCount = static_cast<std::uint32_t>(std::min<std::uint64_t>(usable / rowPitch, rect.m_height));
                if (rowCount > 0) {
                    const TerrainTexelRect top{ rect.m_x, rect.m_y, rect.m_width, rowCount };
                    plan.m_uploads.push_back(top);
                    plan.m_uploadBytes += ComputeTerrainTexelUploadBytes(top);
                    plan.m_deferred.push_back({ rect.m_x, rect.m_y + rowCount, rect.m_width, rect.m_height - rowCount });
                    continue;
                }
            }
            plan.m_deferred.push_back(rect);
        }
        return plan;
    }
} // namespace Engine
