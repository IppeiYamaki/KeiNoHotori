#include "Engine/Utility/Math/Matrix3x3.h"

#include <cmath>
#include <cstddef>

namespace Engine {
    namespace {
        /// @brief 逆行列を作らない、行列式の大きさ（対角の積の大きさに対する割合）。
        constexpr float kSingularRatio = 1.0e-9f;

        [[nodiscard]] bool IsFiniteMatrix(const Matrix3x3& matrix) {
            for (const auto& row : matrix.m_rows) {
                for (const float value : row) {
                    if (!std::isfinite(value)) {
                        return false;
                    }
                }
            }
            return true;
        }
    } // namespace

    Matrix3x3 Matrix3x3::Diagonal(float value) {
        Matrix3x3 matrix;
        for (std::size_t i = 0; i < 3; ++i) {
            matrix.m_rows[i][i] = value;
        }
        return matrix;
    }

    Vector3 Matrix3x3::Multiply(const Vector3& vector) const {
        return {
            m_rows[0][0] * vector.x + m_rows[0][1] * vector.y + m_rows[0][2] * vector.z,
            m_rows[1][0] * vector.x + m_rows[1][1] * vector.y + m_rows[1][2] * vector.z,
            m_rows[2][0] * vector.x + m_rows[2][1] * vector.y + m_rows[2][2] * vector.z,
        };
    }

    Matrix3x3 Matrix3x3::operator+(const Matrix3x3& rhs) const {
        Matrix3x3 result;
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) {
                result.m_rows[i][j] = m_rows[i][j] + rhs.m_rows[i][j];
            }
        }
        return result;
    }

    Matrix3x3 Matrix3x3::operator*(float scale) const {
        Matrix3x3 result;
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) {
                result.m_rows[i][j] = m_rows[i][j] * scale;
            }
        }
        return result;
    }

    Matrix3x3 OuterProduct(const Vector3& u) {
        Matrix3x3 matrix;
        const float values[3] = { u.x, u.y, u.z };
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) {
                matrix.m_rows[i][j] = values[i] * values[j];
            }
        }
        return matrix;
    }

    Matrix3x3 InvertSymmetric(const Matrix3x3& matrix) {
        const auto& m = matrix.m_rows;
        // 余因子（対称なので、転置しても同じ）
        const float c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1];
        const float c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2];
        const float c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
        const float determinant = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
        const float scale = std::fabs(m[0][0] * m[1][1] * m[2][2]);
        if (!(std::fabs(determinant) > kSingularRatio * scale) || !std::isfinite(determinant) || !(scale > 0.0f)) {
            return Matrix3x3::Zero();
        }
        const float inverseDeterminant = 1.0f / determinant;
        Matrix3x3 result;
        result.m_rows[0][0] = c00 * inverseDeterminant;
        result.m_rows[1][0] = c01 * inverseDeterminant;
        result.m_rows[2][0] = c02 * inverseDeterminant;
        result.m_rows[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * inverseDeterminant;
        result.m_rows[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * inverseDeterminant;
        result.m_rows[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * inverseDeterminant;
        result.m_rows[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * inverseDeterminant;
        result.m_rows[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * inverseDeterminant;
        result.m_rows[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * inverseDeterminant;
        return IsFiniteMatrix(result) ? result : Matrix3x3::Zero();
    }

    Matrix3x3 ZeroAxis(const Matrix3x3& matrix, int axis) {
        Matrix3x3 result = matrix;
        const std::size_t index = static_cast<std::size_t>(axis);
        for (std::size_t i = 0; i < 3; ++i) {
            result.m_rows[index][i] = 0.0f;
            result.m_rows[i][index] = 0.0f;
        }
        return result;
    }
} // namespace Engine
