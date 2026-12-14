#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

/// @brief 谷の試作（Prototypes/Valley）が書き出した格子の値（Assets/Valley/。D3D12 に触れない CPU の値）。
/// @note  試作は「x が東、z が南、行は北から南」の右手の並びなので、読むときに行を反転して、Engine の左手の座標（x が東、z が北）にする。
///        並びは z の行ごとに x の順（Engine::TerrainHeightField と同じ）。流れの z の成分も符号を反転してある。
struct ValleyData final {
    /// @brief x の向きの点の数（試作の幅）。
    static constexpr std::uint32_t kSampleCountX = 181;
    /// @brief z の向きの点の数（試作の奥行き）。
    static constexpr std::uint32_t kSampleCountZ = 351;
    /// @brief 枡の大きさ（メートル）。
    static constexpr float kCellSize = 1.0f;
    /// @brief 水位の「水が無い」印（試作の NO_WATER と同じ）。
    static constexpr float kNoWater = -1000.0f;

    std::vector<float> m_heights;         ///< 地面の高さ（m）
    std::vector<float> m_waterLevels;     ///< 水面の高さ（m。水が無い所は kNoWater）
    std::vector<std::uint8_t> m_walkable; ///< 歩けるか（0 か 255）
    std::vector<float> m_flowX;           ///< 流れの x の速さ（m/s）
    std::vector<float> m_flowZ;           ///< 流れの z の速さ（m/s。Engine の座標の向き）
    std::vector<float> m_flowDepth;       ///< 焼いた水深（m）
    std::vector<std::uint8_t> m_foam;     ///< 泡の多さ（0〜255）

    /// @brief 点の数（x × z）。
    [[nodiscard]] static constexpr std::size_t GetSampleCount() { return static_cast<std::size_t>(kSampleCountX) * kSampleCountZ; }
};

/// @brief 試作の座標（x が東、z が南）の z を、Engine の座標（z が北）にする。
/// @param prototypeZ 試作の z（m）
/// @return Engine の z（m）
[[nodiscard]] constexpr float ToEngineValleyZ(float prototypeZ) {
    return static_cast<float>(ValleyData::kSampleCountZ - 1) * ValleyData::kCellSize - prototypeZ;
}

/// @brief 行を反転する（北から南の並びを、南から北の並びにする）。
/// @tparam T 要素の型
/// @param values 値（elementsPerSample × 点の数）
/// @param rowLength 1 行の要素の数
template <typename T>
void FlipValleyRows(std::span<T> values, std::size_t rowLength) {
    const std::size_t rowCount = values.size() / rowLength;
    for (std::size_t row = 0; row < rowCount / 2; ++row) {
        const std::span<T> first = values.subspan(row * rowLength, rowLength);
        const std::span<T> last = values.subspan((rowCount - 1 - row) * rowLength, rowLength);
        for (std::size_t i = 0; i < rowLength; ++i) {
            const T value = first[i];
            first[i] = last[i];
            last[i] = value;
        }
    }
}

/// @brief フォルダから谷の格子の値を読む。
/// @param directory valley_height.r32 などのあるフォルダ
/// @return ファイルが無い、大きさが合わない、値が有限でないなら Error を出して std::nullopt
[[nodiscard]] std::optional<ValleyData> TryLoadValleyData(const std::filesystem::path& directory);

/// @brief 点ごとの、一番近い水の点までのおおよその距離（m。水の点は 0。斜めを √2 で数える 2 回の走査）。
/// @param waterLevels 水位（kSampleCountX × kSampleCountZ 個）
/// @return 距離（同じ並び）。水が 1 つも無ければ、どの点も大きな値
[[nodiscard]] std::vector<float> ComputeValleyShoreDistances(std::span<const float> waterLevels);
