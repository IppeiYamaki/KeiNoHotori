#include "Engine/Graphics/Terrain/TerrainValueLayer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <utility>

#include "Engine/Graphics/Terrain/TerrainHeightField.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    std::optional<TerrainValueLayer> TerrainValueLayer::TryCreate(std::vector<std::uint8_t> values, std::uint32_t sampleCountX, std::uint32_t sampleCountZ, float cellSize) {
        // 点の数と枡の大きさの範囲は、TerrainHeightField と同じ（同じ格子に重ねる値）
        if (sampleCountX < TerrainHeightField::kMinSampleCount || sampleCountX > TerrainHeightField::kMaxSampleCount || sampleCountZ < TerrainHeightField::kMinSampleCount ||
            sampleCountZ > TerrainHeightField::kMaxSampleCount) {
            ENGINE_LOG_ERROR(std::format("failed: terrain value layer sample counts must be {} to {} (x {}, z {}).", TerrainHeightField::kMinSampleCount,
                TerrainHeightField::kMaxSampleCount, sampleCountX, sampleCountZ));
            return std::nullopt;
        }
        const std::size_t expectedCount = static_cast<std::size_t>(sampleCountX) * sampleCountZ;
        if (values.size() != expectedCount) {
            ENGINE_LOG_ERROR(std::format("failed: terrain value layer value count {} does not match the sample counts {} x {} ({}).", values.size(), sampleCountX, sampleCountZ,
                expectedCount));
            return std::nullopt;
        }
        if (!std::isfinite(cellSize) || !(cellSize > 0.0f) || cellSize > TerrainHeightField::kMaxCellSize) {
            ENGINE_LOG_ERROR(std::format("failed: terrain value layer cell size must be positive, finite, and at most {} (cell size {}).", TerrainHeightField::kMaxCellSize,
                cellSize));
            return std::nullopt;
        }
        TerrainValueLayer layer;
        layer.m_values = std::move(values);
        layer.m_sampleCountX = sampleCountX;
        layer.m_sampleCountZ = sampleCountZ;
        layer.m_cellSize = cellSize;
        return layer;
    }

    std::uint8_t TerrainValueLayer::GetSample(std::uint32_t x, std::uint32_t z) const {
        ENGINE_ASSERT(x < m_sampleCountX && z < m_sampleCountZ, "Terrain value layer sample index is out of range.");
        const std::uint32_t clampedX = std::min(x, m_sampleCountX - 1);
        const std::uint32_t clampedZ = std::min(z, m_sampleCountZ - 1);
        return m_values[static_cast<std::size_t>(clampedZ) * m_sampleCountX + clampedX];
    }

    std::optional<float> TerrainValueLayer::TryGetValue(float x, float z) const {
        // 外か（縁の上は含む）。大きさと比べる（TerrainHeightField::TryLocateCell と同じ決まり）
        const std::uint32_t cellCountX = m_sampleCountX - 1;
        const std::uint32_t cellCountZ = m_sampleCountZ - 1;
        const float sizeX = static_cast<float>(cellCountX) * m_cellSize;
        const float sizeZ = static_cast<float>(cellCountZ) * m_cellSize;
        if (!std::isfinite(x) || !std::isfinite(z) || x < 0.0f || z < 0.0f || x > sizeX || z > sizeZ) {
            return std::nullopt;
        }
        const float cellsX = x / m_cellSize;
        const float cellsZ = z / m_cellSize;
        const std::uint32_t cellX = std::min(static_cast<std::uint32_t>(cellsX), cellCountX - 1);
        const std::uint32_t cellZ = std::min(static_cast<std::uint32_t>(cellsZ), cellCountZ - 1);
        const float u = std::clamp(cellsX - static_cast<float>(cellX), 0.0f, 1.0f);
        const float v = std::clamp(cellsZ - static_cast<float>(cellZ), 0.0f, 1.0f);
        // 枡の 4 つの角の値を、x の向き、z の向きの順に補う（near と far は Windows のヘッダーのマクロなので、名前に使わない）
        const float lowRow = Math::Lerp(static_cast<float>(GetSample(cellX, cellZ)), static_cast<float>(GetSample(cellX + 1, cellZ)), u);
        const float highRow = Math::Lerp(static_cast<float>(GetSample(cellX, cellZ + 1)), static_cast<float>(GetSample(cellX + 1, cellZ + 1)), u);
        return Math::Lerp(lowRow, highRow, v) / 255.0f;
    }
} // namespace Engine
