#pragma once

namespace hub {
    /// @brief 2 次元のベクトル（画面の座標、UV など）。
    struct Vector2 final {
        float x = 0.0f;
        float y = 0.0f;

        constexpr Vector2() noexcept = default;
        constexpr Vector2(float inX, float inY) noexcept : x(inX), y(inY) {}

        [[nodiscard]] static constexpr Vector2 Zero() noexcept { return {}; }
        [[nodiscard]] static constexpr Vector2 One() noexcept { return { 1.0f, 1.0f }; }

        [[nodiscard]] constexpr Vector2 operator+() const noexcept { return *this; }
        [[nodiscard]] constexpr Vector2 operator-() const noexcept { return { -x, -y }; }
        [[nodiscard]] constexpr Vector2 operator+(const Vector2& rhs) const noexcept { return { x + rhs.x, y + rhs.y }; }
        [[nodiscard]] constexpr Vector2 operator-(const Vector2& rhs) const noexcept { return { x - rhs.x, y - rhs.y }; }
        [[nodiscard]] constexpr Vector2 operator*(float scale) const noexcept { return { x * scale, y * scale }; }
        [[nodiscard]] constexpr Vector2 operator/(float scale) const noexcept { return { x / scale, y / scale }; }
        Vector2& operator+=(const Vector2& rhs) noexcept { return *this = *this + rhs; }
        Vector2& operator-=(const Vector2& rhs) noexcept { return *this = *this - rhs; }
        Vector2& operator*=(float scale) noexcept { return *this = *this * scale; }
        Vector2& operator/=(float scale) noexcept { return *this = *this / scale; }
        [[nodiscard]] constexpr bool operator==(const Vector2& rhs) const noexcept = default;

        /// @brief 内積。
        [[nodiscard]] constexpr float Dot(const Vector2& rhs) const noexcept { return x * rhs.x + y * rhs.y; }

        /// @brief 長さの 2 乗（比べるだけなら平方根のいらないこちらを使う）。
        [[nodiscard]] constexpr float LengthSquared() const noexcept { return Dot(*this); }

        /// @brief 長さ。
        [[nodiscard]] float Length() const noexcept;

        /// @brief 長さを 1 にしたベクトル。長さが 0 に近いときはゼロベクトルを返す。
        [[nodiscard]] Vector2 Normalized() const noexcept;
    };

    [[nodiscard]] constexpr Vector2 operator*(float scale, const Vector2& vector) noexcept { return vector * scale; }

    /// @brief 線形補間。t が 0 なら from、1 なら to。
    [[nodiscard]] constexpr Vector2 Lerp(const Vector2& from, const Vector2& to, float t) noexcept { return from + (to - from) * t; }
} // namespace hub
