#pragma once

namespace hub::math {
    /// @brief 円周率。
    inline constexpr float kPi = 3.14159265358979323846f;

    /// @brief 誤差を許して等しいとみなす差の既定値。
    inline constexpr float kEpsilon = 1.0e-6f;

    /// @brief 度をラジアンに変える。
    [[nodiscard]] constexpr float ToRadians(float degrees) noexcept { return degrees * (kPi / 180.0f); }

    /// @brief ラジアンを度に変える。
    [[nodiscard]] constexpr float ToDegrees(float radians) noexcept { return radians * (180.0f / kPi); }

    /// @brief 線形補間。t が 0 なら from、1 なら to。
    [[nodiscard]] constexpr float Lerp(float from, float to, float t) noexcept { return from + (to - from) * t; }
} // namespace hub::math
