#pragma once

#include <optional>

#include "Engine/Scene/Physics/CollisionShape.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 2 つの形の接触。
    /// @note  m_penetration は、離すのに動かす最も短い距離を求めたもの。ただし、法線を安定させるため、ほぼ同じ深さなら面の向きを選び、
    ///        距離が座標の丸めの誤差ほどしかないときは、その向きに確実に離れる長さにするので、最も短い距離より少し
    ///        （その 0.1% と、形の大きさの 0.0001% と、座標の大きさの 0.0002% を足したくらいまで）長いことがある。
    struct CollisionContact final {
        Vector3 m_normal;           ///< b から a へ向く法線（長さ 1）。a をこの向きに m_penetration だけ動かすと離れる
        Vector3 m_point;            ///< 接触点（ワールド。重なっている部分の真ん中あたり。深くめり込んでいても、重なっている部分から外れないように寄せる）
        float m_penetration = 0.0f; ///< めり込みの量（0 より大きい。離すのに動かす距離）
    };

    /// @brief a と b が重なっていれば、その接触を求める。
    /// @param a 一方の形（法線はこちらへ向く）
    /// @param b もう一方の形
    /// @return 重なっていれば接触。重なっていなければ空。接しているだけ（めり込みが 0）のときは、重なっていないとする
    /// @note  離す向きが 1 つに決まらないときの法線:
    ///        - 球どうしの中心が重なったとき: 上（+Y）
    ///        - 球の中心がカプセルの線分の上にあるとき: 線分に直交する向き（上が直交していれば上）
    ///        - カプセルの線分どうしが交わる・重なるとき: 2 つの線分に直交する向き
    ///        - 箱が絡む組で、押し出しの長さが同じ面が複数あるとき: 先に調べた面の軸（箱の X、Y、Z の順）
    [[nodiscard]] std::optional<CollisionContact> TryGetContact(const CollisionShape& a, const CollisionShape& b);
} // namespace Engine
