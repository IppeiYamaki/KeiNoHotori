#pragma once

#include <cstdint>

// Windows のヘッダ（<wrl/client.h> など）を含まない（AssetManager.h と Font.h が include する。Windows のヘッダの small などのマクロを、
// それらを include する所に持ち込まないため）

namespace Engine {
    /// @brief 字体の太さ（DirectWrite の 400 と 700）。
    enum class FontWeight : std::uint8_t {
        Normal, ///< 標準（400）
        Bold,   ///< 太字（700）
    };

    /// @brief 字体の行の箱（1 em に対する割合）。
    struct FontLineMetrics {
        float m_ascent = 0.0f;  ///< 基準線から上の高さ
        float m_descent = 0.0f; ///< 基準線から下の深さ（正の値）
        float m_lineGap = 0.0f; ///< 行と行の間に足す空き
    };
} // namespace Engine
