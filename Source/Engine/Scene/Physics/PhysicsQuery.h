#pragma once

#include <limits>
#include <optional>
#include <vector>

#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/Physics/CollisionShape.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Ray.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class Collider;
    class Scene;

    /// @brief Scene の Collider へのレイの問い合わせの結果（TryRaycast）。
    struct RaycastHit final {
        Vector3 m_point;                      ///< 当たった点（ワールド）
        Vector3 m_normal;                     ///< 当たった面の外向きの法線（長さ 1）
        float m_distance = 0.0f;              ///< レイの始点からの距離（0 以上。ワールドの長さ）
        const Collider* m_collider = nullptr; ///< 当たった Collider（そのフレームの中だけ使える。ENG-OBJ-002。書き換えるなら、m_gameObject を Scene::Resolve で戻す）
        GameObjectHandle m_gameObject;        ///< 当たった物（フレームをまたいで覚えるときはこちら）
    };

    /// @brief 問い合わせで調べる相手の絞り込み。
    /// @note  絞り込む前の相手は、物理が当たりを調べる相手と同じ（PhysicsSystem::IsInPhysics。OnStart が済んで動いていて、取り除く予約も、自分と祖先の
    ///        破棄の予約も無い Collider。静的な物も含む）。そのフレームに付けた Collider は、区切りまで登録簿に無く、OnStart（次のフレーム）の前は相手にならない。
    struct PhysicsQueryFilter final {
        bool m_shouldHitTriggers = false; ///< Trigger の Collider にも当てるか（既定は当てない。地面や視線を調べるときに、領域の印に止まらないように）
        GameObjectHandle m_excluded;      ///< 除く物（この GameObject と、その子孫の Collider は調べない。空か古い Handle なら除かない）
    };

    /// @brief scene の Collider の中で、ray に最も近く当たる物を求める。
    /// @param scene       調べる Scene（Component からは GetScene()）
    /// @param ray         レイ（IsValid でなければ、アサートせずに空を返す）
    /// @param maxDistance 届く距離（0 以上。+inf でよい（上限なし）。負か NaN ならアサートして空）
    /// @param filter      絞り込み
    /// @return 最も近い当たり（同じ距離なら登録簿で先の物）。当たらなければ std::nullopt
    /// @note  形は、呼んだときの Transform から作る（Update の中で呼ぶと、物理の結果より新しい位置で調べる）。始点が形の中にある形には当てない
    ///        （面の上の始点は、中へ向かえば距離 0 で当たる。TryRaycastShape と同じ）。押し戻しの後に残るめり込み（PhysicsSystem::SetAllowedPenetration）
    ///        のため、物の底の面から下へ撃つと床の中から始まって当たらない。中心から撃ち、m_excluded に自分を渡す。
    [[nodiscard]] std::optional<RaycastHit> TryRaycast(const Scene& scene, const Ray& ray, float maxDistance = std::numeric_limits<float>::infinity(),
        const PhysicsQueryFilter& filter = {});

    /// @brief shape と重なる scene の Collider を、登録簿の順で返す（OverlapSphere / OverlapBox / OverlapCapsule の芯）。
    /// @param shape ワールドの形（CollisionShape::FromSphere などで作る。値は確かめない）
    /// @return 重なった Collider（そのフレームの中だけ使える。ENG-OBJ-004。覚えるなら collider->GetGameObject().GetHandle()）
    /// @note  接しているだけ（めり込みが 0）は重ならない（TryGetContact と同じ）。
    [[nodiscard]] std::vector<const Collider*> OverlapShape(const Scene& scene, const CollisionShape& shape, const PhysicsQueryFilter& filter = {});

    /// @brief 球（中心 center、半径 radius）と重なる Collider。
    /// @return 重なった Collider（そのフレームの中だけ使える）。center が有限でないか、radius が 0 以下か有限でなければ、アサートして空
    [[nodiscard]] std::vector<const Collider*> OverlapSphere(const Scene& scene, const Vector3& center, float radius, const PhysicsQueryFilter& filter = {});

    /// @brief 向きのある箱（中心 center、向き rotation、中心から各面までの距離 halfExtents）と重なる Collider。
    /// @return 重なった Collider（そのフレームの中だけ使える）。center か halfExtents が有限でない、halfExtents に 0 以下がある、rotation が 0 か有限でなければ、
    ///         アサートして空
    [[nodiscard]] std::vector<const Collider*> OverlapBox(const Scene& scene, const Vector3& center, const Quaternion& rotation, const Vector3& halfExtents,
        const PhysicsQueryFilter& filter = {});

    /// @brief カプセル（線分 segmentStart〜segmentEnd を半径 radius で太らせた形）と重なる Collider。
    /// @return 重なった Collider（そのフレームの中だけ使える）。端が有限でないか、radius が 0 以下か有限でなければ、アサートして空
    [[nodiscard]] std::vector<const Collider*> OverlapCapsule(const Scene& scene, const Vector3& segmentStart, const Vector3& segmentEnd, float radius,
        const PhysicsQueryFilter& filter = {});
} // namespace Engine
