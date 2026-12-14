#include "Game/River/ValleyData.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <limits>
#include <string_view>

#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace {
    /// @brief 決まった大きさのファイルを、要素の配列へ読む。
    /// @tparam T 要素の型（float か std::uint8_t）
    /// @param directory フォルダ
    /// @param name      ファイルの名前
    /// @param count     要素の数
    /// @param outValues 読んだ値
    /// @return 読めて大きさも合えば true（違えば Error を出す）
    template <typename T>
    [[nodiscard]] bool TryReadValues(const std::filesystem::path& directory, std::string_view name, std::size_t count, std::vector<T>& outValues) {
        const std::filesystem::path path = directory / name;
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) {
            ENGINE_LOG_ERROR(std::format("The valley file could not be opened: {}", Engine::PathToUtf8(path)));
            return false;
        }
        const std::streamoff size = file.tellg();
        const auto expectedSize = static_cast<std::streamoff>(count * sizeof(T));
        if (size != expectedSize) {
            ENGINE_LOG_ERROR(std::format("The valley file has the wrong size ({} bytes, expected {}): {}", static_cast<long long>(size), static_cast<long long>(expectedSize), Engine::PathToUtf8(path)));
            return false;
        }
        outValues.resize(count);
        file.seekg(0);
        file.read(reinterpret_cast<char*>(outValues.data()), expectedSize);
        if (!file) {
            ENGINE_LOG_ERROR(std::format("The valley file could not be read: {}", Engine::PathToUtf8(path)));
            return false;
        }
        return true;
    }

    /// @brief 値がすべて有限か。
    [[nodiscard]] bool AreFinite(std::span<const float> values) {
        return std::all_of(values.begin(), values.end(), [](float value) { return std::isfinite(value); });
    }
} // namespace

std::optional<ValleyData> TryLoadValleyData(const std::filesystem::path& directory) {
    const std::size_t count = ValleyData::GetSampleCount();
    ValleyData data;
    std::vector<float> flow;
    if (!TryReadValues(directory, "valley_height.r32", count, data.m_heights) || !TryReadValues(directory, "valley_water.r32", count, data.m_waterLevels) ||
        !TryReadValues(directory, "valley_walk.r8", count, data.m_walkable) || !TryReadValues(directory, "valley_flow.rg32", count * 2, flow) ||
        !TryReadValues(directory, "valley_flowdepth.r32", count, data.m_flowDepth) || !TryReadValues(directory, "valley_foam.r8", count, data.m_foam)) {
        return std::nullopt;
    }
    if (!AreFinite(data.m_heights) || !AreFinite(data.m_waterLevels) || !AreFinite(flow) || !AreFinite(data.m_flowDepth)) {
        ENGINE_LOG_ERROR(std::format("The valley files contain a value that is not finite: {}", Engine::PathToUtf8(directory)));
        return std::nullopt;
    }
    data.m_flowX.resize(count);
    data.m_flowZ.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        data.m_flowX[i] = flow[i * 2];
        data.m_flowZ[i] = -flow[i * 2 + 1]; // 試作の z は南が正、Engine の z は北が正
    }
    const std::size_t rowLength = ValleyData::kSampleCountX;
    FlipValleyRows<float>(data.m_heights, rowLength);
    FlipValleyRows<float>(data.m_waterLevels, rowLength);
    FlipValleyRows<std::uint8_t>(data.m_walkable, rowLength);
    FlipValleyRows<float>(data.m_flowX, rowLength);
    FlipValleyRows<float>(data.m_flowZ, rowLength);
    FlipValleyRows<float>(data.m_flowDepth, rowLength);
    FlipValleyRows<std::uint8_t>(data.m_foam, rowLength);
    return data;
}

std::vector<float> ComputeValleyShoreDistances(std::span<const float> waterLevels) {
    constexpr float kStraight = ValleyData::kCellSize;
    constexpr float kDiagonal = ValleyData::kCellSize * 1.41421356f;
    const auto width = static_cast<std::ptrdiff_t>(ValleyData::kSampleCountX);
    const auto height = static_cast<std::ptrdiff_t>(ValleyData::kSampleCountZ);
    std::vector<float> distances(waterLevels.size(), std::numeric_limits<float>::max() / 2.0f);
    for (std::size_t i = 0; i < waterLevels.size(); ++i) {
        if (waterLevels[i] != ValleyData::kNoWater) {
            distances[i] = 0.0f;
        }
    }
    const auto relax = [&](std::ptrdiff_t x, std::ptrdiff_t z, std::ptrdiff_t dx, std::ptrdiff_t dz, float step) {
        const std::ptrdiff_t nx = x + dx;
        const std::ptrdiff_t nz = z + dz;
        if (nx >= 0 && nx < width && nz >= 0 && nz < height) {
            float& current = distances[static_cast<std::size_t>(z * width + x)];
            current = std::min(current, distances[static_cast<std::size_t>(nz * width + nx)] + step);
        }
    };
    for (std::ptrdiff_t z = 0; z < height; ++z) {
        for (std::ptrdiff_t x = 0; x < width; ++x) {
            relax(x, z, -1, 0, kStraight);
            relax(x, z, 0, -1, kStraight);
            relax(x, z, -1, -1, kDiagonal);
            relax(x, z, 1, -1, kDiagonal);
        }
    }
    for (std::ptrdiff_t z = height - 1; z >= 0; --z) {
        for (std::ptrdiff_t x = width - 1; x >= 0; --x) {
            relax(x, z, 1, 0, kStraight);
            relax(x, z, 0, 1, kStraight);
            relax(x, z, 1, 1, kDiagonal);
            relax(x, z, -1, 1, kDiagonal);
        }
    }
    return distances;
}
