#include "Hub/Engine/Math/Quaternion.h"

#include <algorithm>
#include <cmath>

#include "Hub/Engine/Math/Detail/DirectXMathBridge.h"
#include "Hub/Engine/Math/MathConstants.h"
#include "Hub/Engine/Math/Matrix.h"

namespace hub {
    using math::detail::Load;
    using math::detail::StoreQuaternion;
    using math::detail::StoreVector3;

    Quaternion Quaternion::FromAxisAngle(const Vector3& axis, float angle) noexcept {
        const Vector3 normalizedAxis = axis.Normalized();
        if (normalizedAxis.LengthSquared() < math::kEpsilon) {
            return Identity();
        }
        return StoreQuaternion(DirectX::XMQuaternionRotationNormal(Load(normalizedAxis), angle));
    }

    Quaternion Quaternion::FromEuler(float pitch, float yaw, float roll) noexcept {
        return StoreQuaternion(DirectX::XMQuaternionRotationRollPitchYaw(pitch, yaw, roll));
    }

    Quaternion Quaternion::FromTo(const Vector3& from, const Vector3& to) noexcept {
        const Vector3 a = from.Normalized();
        const Vector3 b = to.Normalized();
        const float dot = a.Dot(b);
        if (dot > 1.0f - math::kEpsilon) {
            return Identity();
        }
        if (dot < -1.0f + math::kEpsilon) {
            // 正反対の向き: from に垂直な軸の周りに 180 度回す
            Vector3 axis = Vector3::Right().Cross(a);
            if (axis.LengthSquared() < math::kEpsilon) {
                axis = Vector3::Up().Cross(a);
            }
            return FromAxisAngle(axis, math::kPi);
        }
        const Vector3 axis = a.Cross(b);
        return FromAxisAngle(axis, std::acos(dot));
    }

    Quaternion Quaternion::LookRotation(const Vector3& forward, const Vector3& up) noexcept {
        const Vector3 zAxis = forward.Normalized();
        if (zAxis.LengthSquared() < math::kEpsilon) {
            return Identity();
        }
        // 左手系なので Right × Up = Forward、Up × Forward = Right、Forward × Right = Up
        Vector3 xAxis = up.Cross(zAxis).Normalized();
        if (xAxis.LengthSquared() < math::kEpsilon) {
            xAxis = (std::abs(zAxis.y) < 0.9f ? Vector3::Up() : Vector3::Forward()).Cross(zAxis).Normalized();
        }
        const Vector3 yAxis = zAxis.Cross(xAxis);
        // 行ベクトルの規約なので、各行が回した後の各軸になる
        const Matrix rotation({ xAxis.x, xAxis.y, xAxis.z, 0.0f, yAxis.x, yAxis.y, yAxis.z, 0.0f, zAxis.x, zAxis.y, zAxis.z, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f });
        return StoreQuaternion(DirectX::XMQuaternionNormalize(DirectX::XMQuaternionRotationMatrix(Load(rotation))));
    }

    Quaternion Quaternion::operator*(const Quaternion& rhs) const noexcept {
        // XMQuaternionMultiply(Q1, Q2) は「Q1 の後に Q2」の回転を返す
        return StoreQuaternion(DirectX::XMQuaternionMultiply(Load(*this), Load(rhs)));
    }

    Vector3 Quaternion::Rotate(const Vector3& vector) const noexcept {
        return StoreVector3(DirectX::XMVector3Rotate(Load(vector), Load(*this)));
    }

    Quaternion Quaternion::Normalized() const noexcept { return StoreQuaternion(DirectX::XMQuaternionNormalize(Load(*this))); }

    Quaternion Quaternion::Inverse() const noexcept { return StoreQuaternion(DirectX::XMQuaternionInverse(Load(*this))); }

    Vector3 Quaternion::ToEuler() const noexcept {
        // FromEuler の行列 M = Rz(roll) * Rx(pitch) * Ry(yaw) の要素から角度を取り出す
        const Matrix matrix = Matrix::Rotation(*this);
        const float m32 = matrix.Get(2, 1);
        const float pitch = std::asin(-std::clamp(m32, -1.0f, 1.0f));
        if (std::abs(m32) > 1.0f - math::kEpsilon) {
            // ジンバルロック: roll を 0 とみなし、残りを yaw にまとめる
            const float yaw = std::atan2(-matrix.Get(0, 2), matrix.Get(0, 0));
            return { pitch, yaw, 0.0f };
        }
        const float yaw = std::atan2(matrix.Get(2, 0), matrix.Get(2, 2));
        const float roll = std::atan2(matrix.Get(0, 1), matrix.Get(1, 1));
        return { pitch, yaw, roll };
    }

    Quaternion Slerp(const Quaternion& from, const Quaternion& to, float t) noexcept {
        return StoreQuaternion(DirectX::XMQuaternionSlerp(Load(from), Load(to), t));
    }
} // namespace hub
