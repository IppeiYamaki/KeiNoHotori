#pragma once

#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 衝突と Trigger のコールバックに渡す、接触の情報（受け取る側から見た値）。
    /// @note  相手は Handle で持つ（コールバックの後も覚えるなら、使うたびに Scene::Resolve する）。
    ///        接触点、法線、めり込みの量は、押し戻す前に調べたもの（コールバックが呼ばれるときには、もう押し戻してあり、速度も変えてある。
    ///        ぶつかった速さを使うときは、FixedUpdate で速度を覚えておく）。
    ///        Exit では、最後に接触していた固定ステップの値が入る。相手が破棄されて接触が終わったときは、m_other を Resolve できないことがある
    ///        （フレームの区切りの前なら、破棄の予約をされた GameObject か、その子孫が返る。子孫の IsPendingDestroy は区切りまで false のままなので、
    ///        相手が残るかどうかは、Resolve の結果だけでは決められない）。
    struct CollisionInfo final {
        GameObjectHandle m_other;   ///< 相手の GameObject
        Vector3 m_point;            ///< 接触点（ワールド。重なっている部分の真ん中あたり。深くめり込んでいても、重なっている部分から外れないように寄せる）
        Vector3 m_normal;           ///< 法線（相手から自分へ向く。長さ 1）。自分をこの向きに m_penetration だけ動かすと離れる
        float m_penetration = 0.0f; ///< めり込みの量
        float m_impulse = 0.0f;     ///< その固定ステップで押し戻した、法線の衝撃の合計（ニュートン秒。Exit、Trigger の組、その固定ステップで解かなかった組（眠っている物どうし、眠っている物と静的な Collider や Kinematic の物の組など）は 0）。
                                    ///< ぶつかった強さ（音の大きさなど）に使える
    };
} // namespace Engine
