#pragma once

#include <cstdint>
#include <vector>

namespace Engine {
    /// @brief 画像を RGBA8 にした結果（ImageLoader が読み、GraphicsDevice::TryReadBackBuffer が読み戻した絵（RequestReadback で写した物）から作り、ImageWriter が書く）。
    struct ImageData {
        std::uint32_t m_width = 0;
        std::uint32_t m_height = 0;
        std::vector<std::uint8_t> m_pixels; ///< RGBA の順に 1 画素 4 バイト。上の行から、行の間に隙間なし
    };

    /// @brief 線形の RGB の float の画像（Debug のパストレースの蓄積の平均を読み戻した物。ImageWriter の WritePfm が書く。PT0）。
    struct HdrImageData {
        std::uint32_t m_width = 0;
        std::uint32_t m_height = 0;
        std::vector<float> m_pixels; ///< RGB の順に 1 画素 3 つ。上の行から、行の間に隙間なし
    };
} // namespace Engine
