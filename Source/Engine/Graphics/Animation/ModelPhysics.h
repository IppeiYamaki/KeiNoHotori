#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class ModelSkeleton;

    /// @brief 剛体の形が使う大きさの成分の下限（m）。PmxParser が、これより小さい成分（有限でない成分も）をこの値にする。
    inline constexpr float kMinRigidBodySize = 0.001f;

    /// @brief 衝突のグループの数（グループは 0〜15。当たるグループの印の bit の数）。
    inline constexpr std::uint32_t kRigidBodyGroupCount = 16;

    /// @brief 剛体の形（PMX の形の番号のまま）。
    enum class ModelRigidBodyShape : std::uint8_t {
        Sphere = 0,  ///< 球（半径は m_size.x）
        Box = 1,     ///< 箱（半分の大きさは m_size。局所の X、Y、Z の向き）
        Capsule = 2, ///< カプセル（半径は m_size.x。局所の Y の向きに、両端の球の中心の間の長さが m_size.y（0 より大きい））
    };

    /// @brief 剛体の演算（PMX の物理演算の番号のまま）。
    enum class ModelRigidBodyMode : std::uint8_t {
        FollowBone = 0,              ///< 骨に付いて動く（物理では動かず、ほかの剛体を押す）
        Physics = 1,                 ///< 物理で動き、骨の位置と回転を剛体に合わせる
        PhysicsWithBonePosition = 2, ///< 物理で動き、骨の回転だけを剛体に合わせる（骨の位置は、親から計算した位置のまま）
    };

    /// @brief PMX の 1 つの剛体（このフレームワークの座標に直したもの。値は PmxParser が直してあり、どれも有限の値）。
    /// @note  位置と向きは、モデルの空間の休みの姿勢。向きは局所の軸が PMX と同じ物を指す形（ConvertMmdFrameRotation）なので、
    ///        大きさは PMX の値の 0.08 倍で、符号は変えない。
    struct ModelRigidBody {
        std::string m_name;                                         ///< 日本語の名前（UTF-8。空の名前と、同じ名前もある）
        std::int32_t m_boneIndex = -1;                              ///< 付く骨（骨の表の番号。-1 は無し（PMX で正しい値。物理で動く剛体でも、どの骨も動かさない））
        std::uint8_t m_group = 0;                                   ///< 衝突のグループ（0〜15。PMX の値が 15 より大きい剛体は、PmxParser が 0 にしてある（印も 0））
        std::uint16_t m_collisionMask = 0xFFFF;                     ///< 当たるグループの印（bit が 1 のグループと当たる。PMX の非衝突グループフラグの欄の値のまま（MMD の実装と同じ読み方）。
                                                                    ///< 2 つの剛体は、互いの印が相手のグループを持つときだけ当たる。グループが 15 より大きい剛体は、
                                                                    ///< PmxParser が印を 0 にし（グループも 0）、どの剛体とも当たらない）
        ModelRigidBodyShape m_shape = ModelRigidBodyShape::Sphere;  ///< 形
        Vector3 m_size;                                             ///< 大きさ（m。PMX の値 × 0.08。形が使う成分（球とカプセルは x、箱は x、y、z）は kMinRigidBodySize 以上。
                                                                    ///< カプセルの y は 0 より大きい。形が使わない成分は読んだ値のまま（有限でなければ 0））
        Vector3 m_position;                                         ///< 休みの位置（モデルの空間。m。(-x, y, -z) × 0.08）
        Quaternion m_rotation;                                      ///< 休みの向き（モデルの空間。ConvertMmdFrameRotation）
        float m_mass = 1.0f;                                        ///< 質量（PMX の値のまま。物理で動く剛体は 0 より大きい）
        float m_linearDamping = 0.0f;                               ///< 移動の減衰（PMX の値のまま。0〜1 の外もある）
        float m_angularDamping = 0.0f;                              ///< 回転の減衰（PMX の値のまま。0〜1 の外もある）
        float m_restitution = 0.0f;                                 ///< 反発（PMX の値のまま）
        float m_friction = 0.0f;                                    ///< 摩擦（PMX の値のまま）
        ModelRigidBodyMode m_mode = ModelRigidBodyMode::FollowBone; ///< 演算
    };

    /// @brief PMX の 1 つのジョイント（6DOF ばね。このフレームワークの座標に直したもの。値は PmxParser が直してあり、どれも有限の値）。
    /// @note  位置と向きは、モデルの空間の休みの姿勢。制限とばねは、ジョイントの局所の軸ごと（X、Y、Z）で、局所の軸は PMX と同じ物を指す
    ///        （ConvertMmdFrameRotation）ので、移動の制限は PMX の値の 0.08 倍、回転の制限とばねは PMX の値のまま（この表では、符号も下限と上限も入れ替えない）。
    ///        物理の世界へ渡すときは、回転の制限を MMD の Bullet 2.75 の 6DOF と同じ向きに読むため、回転の 3 軸とも下限と上限の符号を変えて入れ替える
    ///        （ModelPhysicsWorld.cpp の ToJoltLimits）。
    ///        軸ごとの下限と上限は、下限 = 上限なら固定、下限 < 上限なら範囲、下限 > 上限なら自由（PMX の値のままの意味）。
    struct ModelPhysicsJoint {
        std::string m_name;          ///< 日本語の名前（UTF-8）
        std::uint32_t m_bodyA = 0;   ///< 剛体 A（剛体の表の番号）
        std::uint32_t m_bodyB = 0;   ///< 剛体 B（剛体の表の番号。A と違う）
        Vector3 m_position;          ///< 休みの位置（モデルの空間。m。(-x, y, -z) × 0.08）
        Quaternion m_rotation;       ///< 休みの向き（モデルの空間。ConvertMmdFrameRotation）
        Vector3 m_translationLower;  ///< 移動の下限（m。局所の軸。PMX の値 × 0.08）
        Vector3 m_translationUpper;  ///< 移動の上限（m。局所の軸。PMX の値 × 0.08）
        Vector3 m_rotationLower;     ///< 回転の下限（ラジアン。局所の軸。PMX の値のまま）
        Vector3 m_rotationUpper;     ///< 回転の上限（ラジアン。局所の軸。PMX の値のまま）
        Vector3 m_translationSpring; ///< 移動のばねの硬さ（局所の軸。PMX の値のまま。0 の軸はばね無し）
        Vector3 m_rotationSpring;    ///< 回転のばねの硬さ（局所の軸。PMX の値のまま。0 の軸はばね無し）
    };

    /// @brief 変わらない剛体とジョイントの表（Mesh が持つ、共有する資産。CPP-OWN-002）。d3d12 も物理エンジンも含まない（Scene の部品からも include できるように。FW12-ARC-002）。
    /// @note  剛体は PMX の剛体の番号のまま。ジョイントは使うものだけ（剛体が -1 か A と B が同じジョイントは PmxParser が除く）を PMX の順に並べる。
    ///        PmxParser の TryParsePmx が、骨の表と一緒に作る（番号の範囲とデータの癖は、作る側が確かめて直してある。約束はアサートで確かめる）。
    ///        骨ごとの「骨を動かす剛体」と「物理の後に計算し直す骨の列」は、作るときに骨の表から 1 回だけ求める（ログは出さない）。
    ///        物ごとの物理の状態（剛体の今の姿勢と速度）は持たない。
    class ModelPhysics final {
    public:
        /// @param rigidBodies 剛体（PMX の番号の順。1 つ以上。骨の番号は -1 か骨の表の中）
        /// @param joints      使うジョイント（PMX の順。剛体の番号は rigidBodies の中で、A と B が違う）
        /// @param skeleton    剛体の骨の番号が指す骨の表（骨の数と計算の順を読む。参照は持たない）
        ModelPhysics(std::vector<ModelRigidBody> rigidBodies, std::vector<ModelPhysicsJoint> joints, const ModelSkeleton& skeleton);

        /// @brief 剛体の表（PMX の番号の順）。
        [[nodiscard]] std::span<const ModelRigidBody> GetRigidBodies() const { return m_rigidBodies; }

        /// @brief 使うジョイントの表（PMX の順）。
        [[nodiscard]] std::span<const ModelPhysicsJoint> GetJoints() const { return m_joints; }

        /// @brief 表を作ったときの骨の数（使う側が、骨の表の骨の数と比べる。Mesh::Create は、違えば断る）。
        [[nodiscard]] std::uint32_t GetBoneCount() const { return m_boneCount; }

        /// @brief 骨を動かす剛体を探す。
        /// @param boneIndex 骨の番号
        /// @return その骨に付く、物理で動く剛体（演算が Physics か PhysicsWithBonePosition）のうち、番号のいちばん小さいもの
        ///         （無い骨と、範囲の外の番号では std::nullopt。同じ骨に付く 2 つ目からの、物理で動く剛体は、骨を動かさない。骨が -1 の剛体はどの骨も動かさない）
        [[nodiscard]] std::optional<std::uint32_t> TryGetDrivingBody(std::uint32_t boneIndex) const;

        /// @brief 物理の後に計算し直す骨の列（骨の番号。骨の表の計算の順）。
        /// @note  骨を動かす剛体がある骨と、その子孫と、それらを回転の付与の元にする骨（とその子孫と付与の先）。計算の順に 1 回たどって決めるので、
        ///        親か付与の元が自分より後に計算される骨は、その親か付与の元が入っても入らない（ポーズの計算と同じく、その値は前の計算のものを読む）。
        ///        骨を動かす剛体が無ければ空。
        [[nodiscard]] std::span<const std::uint32_t> GetRefreshOrder() const { return m_refreshOrder; }

    private:
        std::vector<ModelRigidBody> m_rigidBodies;
        std::vector<ModelPhysicsJoint> m_joints;
        std::vector<std::int32_t> m_drivingBodies; ///< 骨ごとの、骨を動かす剛体の番号（-1 は無し。骨の番号の順）
        std::vector<std::uint32_t> m_refreshOrder;
        std::uint32_t m_boneCount = 0;
    };
} // namespace Engine
