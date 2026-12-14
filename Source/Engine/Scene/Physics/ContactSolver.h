#pragma once

#include <array>
#include <span>

#include "Engine/Scene/Physics/ContactManifold.h"
#include "Engine/Utility/Math/Matrix3x3.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 接触を解く物体 1 つ分（PhysicsSystem が、接触に出てくる Rigidbody ごとに作る。静的な Collider は作らず、番号 -1 にする）。
    struct SolverBody final {
        Vector3 m_velocity;               ///< 重心の速度（解いて書き換える）
        Vector3 m_angularVelocity;        ///< 角速度（解いて書き換える）
        Vector3 m_center;                 ///< 重心（ワールド。接点の腕の根元。Kinematic は GameObject の位置）
        Matrix3x3 m_inverseInertia;       ///< 慣性の逆（ワールドの向き。回らない物と、動かない物は 0）
        float m_inverseMass = 0.0f;       ///< 質量の逆（動かない物は 0）
        Vector3 m_tentativeVelocity;      ///< 接触を調べた形を作るのに使った速度（物理で動かす物は解く前の速度。ほかは 0）
        Vector3 m_tentativeAngularVelocity; ///< 同じく角速度
        bool m_isIntegrated = false;      ///< この固定ステップで物理が位置と回転を進めるか（物理で動かす、起きている物）
        Vector3 m_positionCorrection;     ///< 押し戻しで動かす量（ワールド。SolvePositions が足す。最初は 0）
        Vector3 m_rotationCorrection;     ///< 押し戻しで回す量（ワールドの軸 × ラジアン。SolvePositions が足す。最初は 0）
    };

    /// @brief 接点 1 つ分の解きの状態。
    struct SolverContactPoint final {
        Vector3 m_position;                    ///< 接点（ワールド。接触を調べた形の上）
        float m_penetration = 0.0f;            ///< 接触を調べた形でのめり込み
        float m_normalImpulse = 0.0f;          ///< たまった法線の衝撃（温めた始めの値を入れて渡し、解いた値が返る）
        Vector3 m_frictionImpulse;             ///< たまった摩擦の衝撃（ワールドの向き。温めた始めの値を入れて渡し、解いた値が返る）
        Vector3 m_offsetA;                     ///< A の重心から接点への腕（解く関数が求める）
        Vector3 m_offsetB;                     ///< B の重心から接点への腕（解く関数が求める）
        float m_normalMass = 0.0f;             ///< 法線の向きの有効質量（解く関数が求める）
        std::array<float, 2> m_tangentMass {}; ///< 2 つの摩擦の向きの有効質量（解く関数が求める）
        std::array<float, 2> m_tangentImpulse {}; ///< 2 つの摩擦の向きのたまった衝撃（解く関数が使う）
        float m_targetVelocity = 0.0f;         ///< 法線の向きの目標の速さ（解く関数が求める。負なら近づいてよい）
        float m_estimatedPenetration = 0.0f;   ///< 速度を解いた後の位置でのめり込みの見積もり（SolvePositions が求める）
    };

    /// @brief 接触を解く組 1 つ分。
    struct SolverContact final {
        int m_bodyA = -1;               ///< 法線が向く側の物体（SolverBody の番号。-1 は静的な Collider）
        int m_bodyB = -1;               ///< もう一方の物体（-1 は静的な Collider。m_bodyA と同じ物体にしない）
        Vector3 m_normal;               ///< B から A へ向く法線（長さ 1）
        std::array<SolverContactPoint, ContactManifold::kMaxPoints> m_points {}; ///< 接点（先頭から m_pointCount 個）
        int m_pointCount = 0;           ///< 接点の数（1〜ContactManifold::kMaxPoints）
        float m_friction = 0.0f;        ///< 摩擦の係数
        float m_restitution = 0.0f;     ///< 跳ね返りの係数（0〜1）
        float m_rollingFriction = 0.0f; ///< 転がりの抵抗の係数
        Vector3 m_rollingImpulse;       ///< たまった転がりの抵抗の角の衝撃（ワールド。温めた始めの値を入れて渡し、解いた値が返る）
        std::array<Vector3, 2> m_tangents {};          ///< 法線に直交する 2 つの向き（摩擦と転がりの抵抗の向き。解く関数が求める）
        std::array<float, 2> m_rollingMass {};         ///< 2 つの向きのまわりの回りにくさ（解く関数が求める）
        std::array<float, 2> m_rollingTangentImpulse {}; ///< 2 つの向きのたまった転がりの抵抗（解く関数が使う）
        float m_rollingRadius = 0.0f;   ///< 転がりの抵抗の腕（物理で動かす側の重心から接点までの長さの平均。解く関数が求める）
    };

    /// @brief 解き方の値。
    struct SolverSettings final {
        float m_timeStep = 1.0f / 60.0f;          ///< 固定ステップの間隔（秒。0 より大きい）
        int m_iterations = 8;                     ///< 速度と押し戻しを、それぞれ繰り返す回数（1 以上）
        float m_allowedPenetration = 0.005f;      ///< 位置で直さずに残してよいめり込み（0 より大きい）
        float m_restitutionThreshold = 1.0f;      ///< これより遅く近づく接触では跳ね返らない（メートル毎秒）
        float m_positionCorrectionRate = 0.4f;    ///< 押し戻しの繰り返しで、1 回に直すめり込みの割合（0 より大きく 1 以下）
    };

    /// @brief 接点ごとの衝撃で速度を解く（逐次の衝撃。温めた始めから、法線・摩擦・転がりの抵抗を m_iterations 回繰り返す）。
    /// @note  法線の向きの近づく速さは、固定ステップの始めに離れていれば、触れるまで近づく速さを許し、触れていれば 0 にする
    ///        （めり込みは位置で直し、速度を足さない）。近づく速さが m_restitutionThreshold より速く、跳ね返りの係数が 0 より大きければ、
    ///        係数を掛けて跳ね返す。摩擦は接点ごとに、法線の衝撃 × 係数の円の中に収める。転がりの抵抗は組ごとに、角速度の差（法線のまわり以外）を減らす
    ///        （上限は 係数 × 法線の衝撃 × 物理で動かす側の重心から接点までの長さ）。
    void SolveVelocities(std::span<SolverBody> bodies, std::span<SolverContact> contacts, const SolverSettings& settings);

    /// @brief 位置を解く: 速度を解いた後の位置で、めり込みを見積もり、m_allowedPenetration を超える分を、m_positionCorrection と
    ///        m_rotationCorrection に足して直す（速度は変えない）。
    void SolvePositions(std::span<SolverBody> bodies, std::span<SolverContact> contacts, const SolverSettings& settings);
} // namespace Engine
