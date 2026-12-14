#pragma once

#include <array>

#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 3 x 3 の行列（慣性の行列に使う。m_rows[行][列]）。
    struct Matrix3x3 final {
        std::array<std::array<float, 3>, 3> m_rows {};

        /// @brief 0 の行列。
        [[nodiscard]] static Matrix3x3 Zero() { return {}; }

        /// @brief 単位行列 × value。
        [[nodiscard]] static Matrix3x3 Diagonal(float value);

        /// @brief 列ベクトル vector に掛ける（行列 × vector）。
        [[nodiscard]] Vector3 Multiply(const Vector3& vector) const;

        /// @brief 成分ごとの和。
        [[nodiscard]] Matrix3x3 operator+(const Matrix3x3& rhs) const;

        /// @brief 成分ごとの倍。
        [[nodiscard]] Matrix3x3 operator*(float scale) const;
    };

    /// @brief 外積の行列 u uᵀ。
    [[nodiscard]] Matrix3x3 OuterProduct(const Vector3& u);

    /// @brief 対称な行列 matrix の逆行列。
    /// @return 行列式が 0 に近い（どれかの向きに回りにくさが無い）か、有限でなければ 0 の行列
    [[nodiscard]] Matrix3x3 InvertSymmetric(const Matrix3x3& matrix);

    /// @brief ワールドの向き axis（0 = X、1 = Y、2 = Z）の行と列を 0 にした行列（その軸のまわりの回転を止める）。
    [[nodiscard]] Matrix3x3 ZeroAxis(const Matrix3x3& matrix, int axis);
} // namespace Engine
