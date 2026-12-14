#pragma once

#include "Hub/Engine/Math/Vector3.h"

namespace hub {
    /// @brief 回転を表すクォータニオン（単位クォータニオンとして使う）。
    /// @note  角度はすべてラジアン。合成は q1 * q2 で「q1 の後に q2」を表す（DirectXMath の XMQuaternionMultiply と同じ順）。
    struct Quaternion final {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float w = 1.0f;

        constexpr Quaternion() noexcept = default;
        constexpr Quaternion(float inX, float inY, float inZ, float inW) noexcept : x(inX), y(inY), z(inZ), w(inW) {}

        /// @brief 回転なし。
        [[nodiscard]] static constexpr Quaternion Identity() noexcept { return {}; }

        /// @brief 軸の周りに angle だけ回す回転。軸は正規化しなくてよい。
        [[nodiscard]] static Quaternion FromAxisAngle(const Vector3& axis, float angle) noexcept;

        /// @brief オイラー角からの回転。回す順は Z（roll）→ X（pitch）→ Y（yaw）。
        [[nodiscard]] static Quaternion FromEuler(float pitch, float yaw, float roll) noexcept;

        /// @brief from の向きを to の向きへ回す最短の回転。
        [[nodiscard]] static Quaternion FromTo(const Vector3& from, const Vector3& to) noexcept;

        /// @brief 前（+Z）を forward に、上（+Y）をできるだけ up に向ける回転。
        /// @note  forward と up が平行なときは、別の上の向きを選ぶ。forward が長さ 0 なら回転なし。
        [[nodiscard]] static Quaternion LookRotation(const Vector3& forward, const Vector3& up) noexcept;

        /// @brief 「この回転の後に rhs の回転」をまとめた回転。
        [[nodiscard]] Quaternion operator*(const Quaternion& rhs) const noexcept;
        Quaternion& operator*=(const Quaternion& rhs) noexcept { return *this = *this * rhs; }
        [[nodiscard]] constexpr bool operator==(const Quaternion& rhs) const noexcept = default;

        /// @brief ベクトルを回す。
        [[nodiscard]] Vector3 Rotate(const Vector3& vector) const noexcept;

        /// @brief 長さを 1 にしたクォータニオン。
        [[nodiscard]] Quaternion Normalized() const noexcept;

        /// @brief 逆の回転。
        [[nodiscard]] Quaternion Inverse() const noexcept;

        /// @brief オイラー角（pitch、yaw、roll の順。FromEuler の逆）。
        [[nodiscard]] Vector3 ToEuler() const noexcept;
    };

    /// @brief 球面線形補間。t が 0 なら from、1 なら to。
    [[nodiscard]] Quaternion Slerp(const Quaternion& from, const Quaternion& to, float t) noexcept;
} // namespace hub
