#pragma once

#include <cstdint>

#include "Engine/Utility/Math/Vector3.h"

// 体積の火の薪（燃料の出どころと流れの障害物。LT12 の plan09/final_photo_fire.md の G1）。D3D12 に触れないので、Tests12 が直に試す。

namespace Engine {
    /// @brief 薪の数の上限（計算の定数で渡すカプセルの数）。
    inline constexpr std::uint32_t kFireVolumeMaxLogs = 10;

    /// @brief 薪 1 本（線分と半径のカプセル。位置は火の箱の角からの m）。燃料の出どころと、流れの障害物に使う。
    struct FireVolumeLog final {
        Vector3 m_start;       ///< 線分の端
        Vector3 m_end;         ///< 線分のもう一方の端
        float m_radius = 0.0f; ///< 半径（m）
    };
} // namespace Engine
