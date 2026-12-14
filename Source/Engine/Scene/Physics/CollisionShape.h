#pragma once

#include <cstdint>

#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 当たり判定の形の種類。
    enum class CollisionShapeType : std::uint8_t {
        Sphere,
        Box,
        Capsule,
    };

    /// @brief ワールドでの当たり判定の形。Collider::BuildWorldShape が Transform から作り、PhysicsSystem が使う。
    /// @note  使うメンバは形の種類（m_type）で決まる。
    ///        - 球: m_center、m_radius
    ///        - 箱: m_center、m_axisX / m_axisY / m_axisZ（箱の向き。長さ 1 で互いに直交）、m_halfExtents（それぞれの軸の向きの、中心から面までの距離）
    ///        - カプセル: m_segmentStart、m_segmentEnd、m_radius（線分を半径 m_radius で太らせた形）。m_center は線分の真ん中
    struct CollisionShape final {
        /// @brief 球を作る。
        /// @param center 中心
        /// @param radius 半径（0 以上）
        /// @return 作った球
        [[nodiscard]] static CollisionShape FromSphere(const Vector3& center, float radius);

        /// @brief 箱を作る（向きを回転で指定する）。
        /// @param center      中心
        /// @param rotation    箱の向き（ローカルの X / Y / Z 軸をワールドへ回す回転。有限で 0 でない値。長さが 1 でなければ 1 にしてから使う）
        /// @param halfExtents 中心から各面までの距離（箱のローカルの X / Y / Z ごと。0 以上）
        /// @return 作った箱（rotation が 0 か有限でなければ、アサートで止め、回さない箱にする）
        [[nodiscard]] static CollisionShape FromBox(const Vector3& center, const Quaternion& rotation, const Vector3& halfExtents);

        /// @brief 箱を作る（向きを 3 つの軸で指定する）。
        /// @param center      中心
        /// @param axisX       箱の 1 つ目の軸（長さ 1）
        /// @param axisY       箱の 2 つ目の軸（長さ 1。axisX と直交する）
        /// @param axisZ       箱の 3 つ目の軸（長さ 1。axisX と axisY の両方と直交する）
        /// @param halfExtents 中心から各面までの距離（axisX / axisY / axisZ の向きごと。0 以上）
        /// @return 作った箱
        [[nodiscard]] static CollisionShape FromBoxAxes(const Vector3& center, const Vector3& axisX, const Vector3& axisY, const Vector3& axisZ,
            const Vector3& halfExtents);

        /// @brief カプセルを作る（線分 [segmentStart, segmentEnd] を半径 radius で太らせた形）。
        /// @param segmentStart 線分の一方の端
        /// @param segmentEnd   線分のもう一方の端（segmentStart と同じなら球と同じ形）
        /// @param radius       半径（0 以上）
        /// @return 作ったカプセル
        [[nodiscard]] static CollisionShape FromCapsule(const Vector3& segmentStart, const Vector3& segmentEnd, float radius);

        CollisionShapeType m_type = CollisionShapeType::Sphere;
        Vector3 m_center;
        Vector3 m_axisX = Vector3::Right();
        Vector3 m_axisY = Vector3::Up();
        Vector3 m_axisZ = Vector3::Forward();
        Vector3 m_halfExtents;
        Vector3 m_segmentStart;
        Vector3 m_segmentEnd;
        float m_radius = 0.0f;
    };

    /// @brief shape を囲む球（重なりの大まかな判定に使う）。
    /// @param shape 囲む形
    /// @return m_center と m_radius だけを使う球
    [[nodiscard]] CollisionShape GetBoundingSphere(const CollisionShape& shape);
} // namespace Engine
