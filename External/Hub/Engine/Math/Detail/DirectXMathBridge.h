#pragma once

// このモジュールの .cpp の中だけで include する内部用のヘッダ。公開ヘッダからも、ほかのモジュールからも include しない（DX11-MATH-001、HUB-DEP-003）。

#include <DirectXMath.h>

#include "Hub/Engine/Math/Matrix.h"
#include "Hub/Engine/Math/Quaternion.h"
#include "Hub/Engine/Math/Vector3.h"

namespace hub::math::detail {
    [[nodiscard]] inline DirectX::XMVECTOR Load(const Vector3& vector) noexcept {
        const DirectX::XMFLOAT3 value{ vector.x, vector.y, vector.z };
        return DirectX::XMLoadFloat3(&value);
    }

    [[nodiscard]] inline DirectX::XMVECTOR Load(const Quaternion& quaternion) noexcept {
        const DirectX::XMFLOAT4 value{ quaternion.x, quaternion.y, quaternion.z, quaternion.w };
        return DirectX::XMLoadFloat4(&value);
    }

    [[nodiscard]] inline DirectX::XMMATRIX Load(const Matrix& matrix) noexcept {
        return DirectX::XMLoadFloat4x4(reinterpret_cast<const DirectX::XMFLOAT4X4*>(matrix.GetData()));
    }

    [[nodiscard]] inline Vector3 StoreVector3(DirectX::FXMVECTOR vector) noexcept {
        DirectX::XMFLOAT3 value;
        DirectX::XMStoreFloat3(&value, vector);
        return { value.x, value.y, value.z };
    }

    [[nodiscard]] inline Quaternion StoreQuaternion(DirectX::FXMVECTOR vector) noexcept {
        DirectX::XMFLOAT4 value;
        DirectX::XMStoreFloat4(&value, vector);
        return { value.x, value.y, value.z, value.w };
    }

    [[nodiscard]] inline Matrix StoreMatrix(DirectX::FXMMATRIX matrix) noexcept {
        DirectX::XMFLOAT4X4 value;
        DirectX::XMStoreFloat4x4(&value, matrix);
        std::array<float, 16> elements;
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                elements[static_cast<std::size_t>(row * 4 + column)] = value.m[row][column];
            }
        }
        return Matrix(elements);
    }
} // namespace hub::math::detail
