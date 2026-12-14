#pragma once

namespace hub {
    /// @brief 3 次元のベクトル（位置、方向、大きさ）。座標系は左手系・Y が上・Z が前。
    struct Vector3 final {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;

        constexpr Vector3() noexcept = default;
        constexpr Vector3(float inX, float inY, float inZ) noexcept : x(inX), y(inY), z(inZ) {}

        [[nodiscard]] static constexpr Vector3 Zero() noexcept { return {}; }
        [[nodiscard]] static constexpr Vector3 One() noexcept { return { 1.0f, 1.0f, 1.0f }; }
        [[nodiscard]] static constexpr Vector3 Right() noexcept { return { 1.0f, 0.0f, 0.0f }; }
        [[nodiscard]] static constexpr Vector3 Up() noexcept { return { 0.0f, 1.0f, 0.0f }; }
        [[nodiscard]] static constexpr Vector3 Forward() noexcept { return { 0.0f, 0.0f, 1.0f }; }

        [[nodiscard]] constexpr Vector3 operator+() const noexcept { return *this; }
        [[nodiscard]] constexpr Vector3 operator-() const noexcept { return { -x, -y, -z }; }
        [[nodiscard]] constexpr Vector3 operator+(const Vector3& rhs) const noexcept { return { x + rhs.x, y + rhs.y, z + rhs.z }; }
        [[nodiscard]] constexpr Vector3 operator-(const Vector3& rhs) const noexcept { return { x - rhs.x, y - rhs.y, z - rhs.z }; }
        [[nodiscard]] constexpr Vector3 operator*(float scale) const noexcept { return { x * scale, y * scale, z * scale }; }
        [[nodiscard]] constexpr Vector3 operator/(float scale) const noexcept { return { x / scale, y / scale, z / scale }; }
        Vector3& operator+=(const Vector3& rhs) noexcept { return *this = *this + rhs; }
        Vector3& operator-=(const Vector3& rhs) noexcept { return *this = *this - rhs; }
        Vector3& operator*=(float scale) noexcept { return *this = *this * scale; }
        Vector3& operator/=(float scale) noexcept { return *this = *this / scale; }
        [[nodiscard]] constexpr bool operator==(const Vector3& rhs) const noexcept = default;

        /// @brief 成分ごとの積（大きさを掛けるとき用）。
        [[nodiscard]] constexpr Vector3 Scale(const Vector3& rhs) const noexcept { return { x * rhs.x, y * rhs.y, z * rhs.z }; }

        /// @brief 内積。
        [[nodiscard]] constexpr float Dot(const Vector3& rhs) const noexcept { return x * rhs.x + y * rhs.y + z * rhs.z; }

        /// @brief 外積（左手系）。Right().Cross(Up()) は Forward() になる。
        [[nodiscard]] constexpr Vector3 Cross(const Vector3& rhs) const noexcept {
            return { y * rhs.z - z * rhs.y, z * rhs.x - x * rhs.z, x * rhs.y - y * rhs.x };
        }

        /// @brief 長さの 2 乗（比べるだけなら平方根のいらないこちらを使う）。
        [[nodiscard]] constexpr float LengthSquared() const noexcept { return Dot(*this); }

        /// @brief 長さ。
        [[nodiscard]] float Length() const noexcept;

        /// @brief 長さを 1 にしたベクトル。長さが 0 に近いときはゼロベクトルを返す。
        [[nodiscard]] Vector3 Normalized() const noexcept;
    };

    [[nodiscard]] constexpr Vector3 operator*(float scale, const Vector3& vector) noexcept { return vector * scale; }

    /// @brief 線形補間。t が 0 なら from、1 なら to。
    [[nodiscard]] constexpr Vector3 Lerp(const Vector3& from, const Vector3& to, float t) noexcept { return from + (to - from) * t; }
} // namespace hub
