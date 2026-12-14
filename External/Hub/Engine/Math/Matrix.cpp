#include "Hub/Engine/Math/Matrix.h"

#include <cmath>

#include "Hub/Engine/Math/Detail/DirectXMathBridge.h"
#include "Hub/Engine/Math/MathConstants.h"

namespace hub {
    using math::detail::Load;
    using math::detail::StoreMatrix;
    using math::detail::StoreVector3;

    Matrix Matrix::Translation(const Vector3& translation) noexcept {
        return StoreMatrix(DirectX::XMMatrixTranslation(translation.x, translation.y, translation.z));
    }

    Matrix Matrix::Scaling(const Vector3& scale) noexcept { return StoreMatrix(DirectX::XMMatrixScaling(scale.x, scale.y, scale.z)); }

    Matrix Matrix::Rotation(const Quaternion& rotation) noexcept { return StoreMatrix(DirectX::XMMatrixRotationQuaternion(Load(rotation))); }

    Matrix Matrix::FromTranslationRotationScale(const Vector3& translation, const Quaternion& rotation, const Vector3& scale) noexcept {
        const DirectX::XMMATRIX matrix = DirectX::XMMatrixScaling(scale.x, scale.y, scale.z) * DirectX::XMMatrixRotationQuaternion(Load(rotation)) * DirectX::XMMatrixTranslation(translation.x, translation.y, translation.z);
        return StoreMatrix(matrix);
    }

    Matrix Matrix::LookAt(const Vector3& eye, const Vector3& target, const Vector3& up) noexcept {
        return StoreMatrix(DirectX::XMMatrixLookAtLH(Load(eye), Load(target), Load(up)));
    }

    Matrix Matrix::LookTo(const Vector3& eye, const Vector3& direction, const Vector3& up) noexcept {
        return StoreMatrix(DirectX::XMMatrixLookToLH(Load(eye), Load(direction), Load(up)));
    }

    Matrix Matrix::Perspective(float fovY, float aspect, float nearZ, float farZ) noexcept {
        return StoreMatrix(DirectX::XMMatrixPerspectiveFovLH(fovY, aspect, nearZ, farZ));
    }

    Matrix Matrix::Orthographic(float width, float height, float nearZ, float farZ) noexcept {
        return StoreMatrix(DirectX::XMMatrixOrthographicLH(width, height, nearZ, farZ));
    }

    Matrix Matrix::operator*(const Matrix& rhs) const noexcept { return StoreMatrix(DirectX::XMMatrixMultiply(Load(*this), Load(rhs))); }

    Matrix Matrix::Inverse(bool* outIsInvertible) const noexcept {
        DirectX::XMVECTOR determinant;
        const DirectX::XMMATRIX inverse = DirectX::XMMatrixInverse(&determinant, Load(*this));
        // |det| は行の長さの積以下（アダマールの不等式）なので、その比で判定すると全体の大きさに左右されない。
        // アフィン変換の行列式は左上の 3x3 の行列式と同じなので、平行移動の行を含めない
        const bool isAffine = Get(0, 3) == 0.0f && Get(1, 3) == 0.0f && Get(2, 3) == 0.0f && Get(3, 3) == 1.0f;
        const int size = isAffine ? 3 : 4;
        float rowLengthProduct = 1.0f;
        for (int row = 0; row < size; ++row) {
            float lengthSquared = 0.0f;
            for (int column = 0; column < size; ++column) {
                lengthSquared += Get(row, column) * Get(row, column);
            }
            rowLengthProduct *= std::sqrt(lengthSquared);
        }
        const bool isInvertible = std::abs(DirectX::XMVectorGetX(determinant)) > math::kEpsilon * rowLengthProduct;
        if (outIsInvertible != nullptr) {
            *outIsInvertible = isInvertible;
        }
        return isInvertible ? StoreMatrix(inverse) : Identity();
    }

    Matrix Matrix::Transposed() const noexcept { return StoreMatrix(DirectX::XMMatrixTranspose(Load(*this))); }

    Vector3 Matrix::TransformPoint(const Vector3& point) const noexcept {
        return StoreVector3(DirectX::XMVector3TransformCoord(Load(point), Load(*this)));
    }

    Vector3 Matrix::TransformDirection(const Vector3& direction) const noexcept {
        return StoreVector3(DirectX::XMVector3TransformNormal(Load(direction), Load(*this)));
    }
} // namespace hub
