#pragma once

#include "Hub/Engine/Math/Vector3.h"

namespace hub {
    /// @brief 4 次元のベクトル（同次座標、色）。
    struct Vector4 final {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float w = 0.0f;

        constexpr Vector4() noexcept = default;
        constexpr Vector4(float inX, float inY, float inZ, float inW) noexcept : x(inX), y(inY), z(inZ), w(inW) {}
        constexpr Vector4(const Vector3& xyz, float inW) noexcept : x(xyz.x), y(xyz.y), z(xyz.z), w(inW) {}

        [[nodiscard]] static constexpr Vector4 Zero() noexcept { return {}; }
        [[nodiscard]] static constexpr Vector4 One() noexcept { return { 1.0f, 1.0f, 1.0f, 1.0f }; }

        [[nodiscard]] constexpr Vector4 operator+() const noexcept { return *this; }
        [[nodiscard]] constexpr Vector4 operator-() const noexcept { return { -x, -y, -z, -w }; }
        [[nodiscard]] constexpr Vector4 operator+(const Vector4& rhs) const noexcept { return { x + rhs.x, y + rhs.y, z + rhs.z, w + rhs.w }; }
        [[nodiscard]] constexpr Vector4 operator-(const Vector4& rhs) const noexcept { return { x - rhs.x, y - rhs.y, z - rhs.z, w - rhs.w }; }
        [[nodiscard]] constexpr Vector4 operator*(float scale) const noexcept { return { x * scale, y * scale, z * scale, w * scale }; }
        [[nodiscard]] constexpr Vector4 operator/(float scale) const noexcept { return { x / scale, y / scale, z / scale, w / scale }; }
        Vector4& operator+=(const Vector4& rhs) noexcept { return *this = *this + rhs; }
        Vector4& operator-=(const Vector4& rhs) noexcept { return *this = *this - rhs; }
        Vector4& operator*=(float scale) noexcept { return *this = *this * scale; }
        Vector4& operator/=(float scale) noexcept { return *this = *this / scale; }
        [[nodiscard]] constexpr bool operator==(const Vector4& rhs) const noexcept = default;

        /// @brief 内積。
        [[nodiscard]] constexpr float Dot(const Vector4& rhs) const noexcept { return x * rhs.x + y * rhs.y + z * rhs.z + w * rhs.w; }

        /// @brief x、y、z の 3 成分。
        [[nodiscard]] constexpr Vector3 Xyz() const noexcept { return { x, y, z }; }
    };

    [[nodiscard]] constexpr Vector4 operator*(float scale, const Vector4& vector) noexcept { return vector * scale; }

    /// @brief 線形補間。t が 0 なら from、1 なら to。
    [[nodiscard]] constexpr Vector4 Lerp(const Vector4& from, const Vector4& to, float t) noexcept { return from + (to - from) * t; }
} // namespace hub
