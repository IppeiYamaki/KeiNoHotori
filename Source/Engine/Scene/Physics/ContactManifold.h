#pragma once

#include <array>
#include <optional>

#include "Engine/Scene/Physics/CollisionContact.h"
#include "Engine/Scene/Physics/CollisionShape.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 接点の組の点 1 つ。
    struct ContactManifoldPoint final {
        Vector3 m_position;         ///< 接点（ワールド。この点で a と b が重なっている区間の真ん中）
        float m_penetration = 0.0f; ///< この点のめり込み（法線の向き。0 より大きい）
    };

    /// @brief 2 つの形の接点の組（面で接するときは 2〜4 点、辺や点で接するときは 1 点）。PhysicsSystem が、物体を回す押し戻しと摩擦に使う。
    /// @note  法線は TryGetContact と同じ（b から a へ向く。長さ 1）。点が 1 つのときは、TryGetContact の接触点とめり込みと同じ値。
    struct ContactManifold final {
        static constexpr int kMaxPoints = 4;

        Vector3 m_normal;                                         ///< b から a へ向く法線（長さ 1）
        std::array<ContactManifoldPoint, kMaxPoints> m_points {}; ///< 接点（先頭から m_pointCount 個）
        int m_pointCount = 0;                                     ///< 接点の数（1〜kMaxPoints）
        CollisionContact m_contact;                               ///< 同じ組の TryGetContact の結果（衝突のコールバックに渡す 1 点）
    };

    /// @brief a と b が重なっていれば、その接点の組を求める。
    /// @param a 一方の形（法線はこちらへ向く）
    /// @param b もう一方の形
    /// @return 重なっていれば接点の組。重なっていなければ空（重なりの判定は TryGetContact と同じ）
    /// @note  法線は TryGetContact の法線を使い、点は次のように作る:
    ///        - 箱が絡む組で、法線がどちらかの箱の面の向きにほぼそろうとき: その面（基準の面）の 4 辺で、相手の形（箱なら基準の面に
    ///          最も向き合う面、カプセルなら線分の両端を基準の面の側へ半径だけ寄せた点）を切り取り、基準の面より内側にある点を接点にする
    ///          （5 点以上なら、最も深い点と、囲む面積が大きくなる点を選んで 4 点にする）。
    ///        - カプセルどうしで、2 本の線分がほぼ平行に重なって並ぶとき: 重なった区間の両端の 2 点。
    ///        - ほか（球が絡む組、辺と辺、角）: TryGetContact の 1 点。
    ///        切り取りで点が 1 つも残らないときも、TryGetContact の 1 点にする。
    [[nodiscard]] std::optional<ContactManifold> TryGetContactManifold(const CollisionShape& a, const CollisionShape& b);
} // namespace Engine
