#pragma once

#include <optional>

#include "Engine/Scene/Physics/CollisionShape.h"
#include "Engine/Utility/Math/Ray.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief レイと 1 つの形の当たり。
    struct ShapeRaycastHit final {
        Vector3 m_point;         ///< 当たった点（ワールド）
        Vector3 m_normal;        ///< 当たった面の外向きの法線（長さ 1）
        float m_distance = 0.0f; ///< 始点からの距離（0 以上。レイの向きは長さ 1 なので、ワールドの長さ）
    };

    /// @brief レイが形に入る所を求める（最も近い 1 つ）。
    /// @param ray         レイ（IsValid でなければ、アサートせずに空を返す。作るときにアサート済みのため）
    /// @param shape       ワールドの形（Collider::BuildWorldShape など。値は確かめない）
    /// @param maxDistance 届く距離（0 以上。+inf でよい（上限なし）。これより遠い当たりは返さない。負か NaN ならアサートして空）
    /// @return 当たればその当たり。当たらない、形が後ろにある、始点が形の中にある、ray が IsValid でないときは std::nullopt
    /// @note  始点が形の中（球: 中心からの距離 < 半径、箱: 全部のスラブの中、カプセル: 線分からの距離 < 半径）にある形には当てない。
    ///        面の上は「中ではない」とし、中へ向かえば距離 0 で当て、外へ向かえば当てない（入る所の距離が 0 以上のときだけ当てる）。接するだけでも当てる。
    ///        半径 0 の球・カプセルと、半分の大きさに 0 のある箱には当たらない。線分の長さが Math::kEpsilon 未満のカプセルは球として調べる。
    ///        法線は、球とカプセルは中心（線分の最も近い点）から当たった点への向き、箱は入ったスラブの軸の、向きと逆の側（半径が Math::kEpsilon
    ///        程度で向きを決められないときは、レイの向きの逆）。軸に平行に円柱の面の上を進むレイは、胴の高さから始まれば当てず、帽子の先から始まれば
    ///        端の球に接して当てる。
    [[nodiscard]] std::optional<ShapeRaycastHit> TryRaycastShape(const Ray& ray, const CollisionShape& shape, float maxDistance);
} // namespace Engine
