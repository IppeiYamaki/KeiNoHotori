#pragma once

#include <optional>
#include <span>

#include "Engine/Scene/Physics/CollisionShape.h"
#include "Engine/Utility/Math/Matrix3x3.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 形の体積（球、箱、カプセル）。
    /// @param shape 形（ワールド）
    /// @return 体積（立方メートル）
    [[nodiscard]] float GetShapeVolume(const CollisionShape& shape);

    /// @brief 形の重心（ワールド。球と箱とカプセルは中心）。
    /// @param shape 形（ワールド）
    /// @return 重心
    [[nodiscard]] Vector3 GetShapeCentroid(const CollisionShape& shape);

    /// @brief 質量 mass の一様な形の、重心のまわりの慣性の行列（ワールドの向き）。
    /// @param shape 形（ワールド）
    /// @param mass  質量
    /// @return 慣性の行列
    [[nodiscard]] Matrix3x3 GetShapeInertia(const CollisionShape& shape, float mass);

    /// @brief 物体の重心と慣性（PhysicsSystem が、物理で動かす Rigidbody ごとに、固定ステップごとに作る）。
    struct BodyMassProperties final {
        Vector3 m_centerOfMass;   ///< 重心（ワールド）
        Matrix3x3 m_inertia;      ///< 重心のまわりの慣性の行列（ワールドの向き）
        bool m_hasShapes = false; ///< 体積のある形から作ったか（false なら、慣性は 0 で、重心は渡した既定の点）
    };

    /// @brief 形 shapes（ワールド）から、質量 mass の物体の重心と慣性を作る。質量は体積の比で形に分ける（同じ密度）。
    /// @param shapes             形（Trigger でない Collider の形。空でもよい）
    /// @param mass               質量（0 より大きい）
    /// @param fallbackCenter     形が無いときの重心（GameObject の位置）
    /// @param centerOfMassOverride 重心を決めて渡すとき（ワールド）。慣性は、形の重心のまわりの慣性を、平行軸の定理でこの点のまわりに移す
    /// @return 重心と慣性
    [[nodiscard]] BodyMassProperties ComputeMassProperties(std::span<const CollisionShape> shapes, float mass, const Vector3& fallbackCenter,
        const std::optional<Vector3>& centerOfMassOverride);
} // namespace Engine
