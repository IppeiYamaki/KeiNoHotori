#include "Engine/Scene/Physics/ShapeRaycast.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief 箱のスラブで、向きの成分の大きさがこれ未満なら、その軸に平行とみなす（向きは長さ 1。これより小さい成分で割ると、スラブまでの距離が
        ///        100 万倍以上になり、丸めの誤差の向きで遠くの当たりが決まるため。平行の軸では割らないので、面の上で始まる平行なレイも NaN にならない）。
        constexpr float kParallelThreshold = Math::kEpsilon;

        /// @brief 2 次式 a t² + 2 b t + c = 0 の 2 つの根を、桁落ちしにくい形で求める（b は「2 b」の b）。片方の根を、b と同じ向きに √判別式 を足した和から
        ///        求め、もう片方を 2 つの根の積（c ÷ a）から求める（解の公式のままでは、b と √判別式 がほぼ同じ大きさのとき、引き算で桁が落ちる）。
        /// @param discriminant 判別式 b² − a c（呼ぶ側が、大きな数どうしを引かない形で求めて渡す。b * b - a * c のままでは、遠くて小さい形で
        ///                     桁が落ち、当たり・外れが逆になる）
        /// @return 根が無ければ false。あれば outMin <= outMax
        [[nodiscard]] bool TrySolveQuadratic(float a, float b, float c, float discriminant, float& outMin, float& outMax) {
            if (discriminant < 0.0f) {
                return false;
            }
            const float root = std::sqrt(discriminant);
            // q = -(b + sign(b) * root)。b が 0 のときは + にする（どちらでも 2 つの根の組は同じ。std::copysign は -0 で - になるので使わない）
            const float q = -(b + (b < 0.0f ? -root : root));
            if (q == 0.0f) {
                // b も √判別式 も 0 なので、根は q ÷ a の重根（もう片方の c ÷ q は 0 で割るので求めない）
                outMin = q / a;
                outMax = outMin;
                return true;
            }
            float t1 = q / a;
            float t2 = c / q;
            if (t1 > t2) {
                std::swap(t1, t2);
            }
            outMin = t1;
            outMax = t2;
            return true;
        }

        /// @brief 入る所の距離が使えるか（0 以上で、届く距離の中）。-0 は 0 にそろえる。
        [[nodiscard]] bool IsUsableEntry(float& entry, float maxDistance) {
            if (entry == 0.0f) {
                entry = 0.0f; // -0 を +0 にする
            }
            return entry >= 0.0f && entry <= maxDistance;
        }

        /// @brief 面の外向きの法線（offset を長さ 1 にする）。offset が短すぎて長さ 1 にできないとき（半径が Math::kEpsilon 程度の形）は、
        ///        レイの向きの逆にする（法線をいつも長さ 1 にするため）。
        [[nodiscard]] Vector3 ToNormal(const Vector3& offset, const Ray& ray) {
            const Vector3 normal = offset.Normalized();
            return normal == Vector3::Zero() ? -ray.GetDirection() : normal;
        }

        /// @brief レイと球（中心 center、半径 radius）。始点が中なら空。
        [[nodiscard]] std::optional<ShapeRaycastHit> TryRaycastSphere(const Ray& ray, const Vector3& center, float radius, float maxDistance) {
            if (!(radius > 0.0f)) {
                return std::nullopt;
            }
            const Vector3 toOrigin = ray.GetOrigin() - center;
            const float c = toOrigin.LengthSquared() - radius * radius;
            if (c < 0.0f) {
                return std::nullopt; // 始点が中
            }
            // |o + t d - c|² = r²（|d| = 1 なので a = 1）。判別式 b² − c は、r² から「レイの直線と中心の距離」の 2 乗を引いた値と同じ
            const float b = ray.GetDirection().Dot(toOrigin);
            const float discriminant = radius * radius - (toOrigin - ray.GetDirection() * b).LengthSquared();
            float entry = 0.0f;
            float exit = 0.0f;
            if (!TrySolveQuadratic(1.0f, b, c, discriminant, entry, exit) || !IsUsableEntry(entry, maxDistance)) {
                return std::nullopt; // 外れる、後ろ、面の上で外向き、届かない
            }
            const Vector3 point = ray.GetPoint(entry);
            return ShapeRaycastHit{ point, ToNormal(point - center, ray), entry };
        }

        /// @brief レイとカプセル（線分 segmentStart〜segmentEnd、半径 radius）。始点が中なら空。
        /// @note  無限の円柱で入る所を求め、その高さが線分の中なら胴の当たり、外なら両端の球の当たり（両端の球は円柱の中にあるので、円柱に入らなければ
        ///        カプセルのどこにも当たらない）。
        ///        形の全体の「中」の判定を先に 1 回だけ行い、円柱の段には「中なら当てない」を当てない（帽子の真上から下へ撃った組が当たるように）。
        [[nodiscard]] std::optional<ShapeRaycastHit> TryRaycastCapsule(const Ray& ray, const Vector3& segmentStart, const Vector3& segmentEnd, float radius, float maxDistance) {
            if (!(radius > 0.0f)) {
                return std::nullopt;
            }
            const Vector3 axis = segmentEnd - segmentStart;
            const float axisLengthSquared = axis.LengthSquared();
            if (axisLengthSquared < Math::kEpsilon * Math::kEpsilon) {
                return TryRaycastSphere(ray, segmentStart, radius, maxDistance); // 線分の長さ 0 は球と同じ形
            }
            const float axisLength = std::sqrt(axisLengthSquared);
            const Vector3 axisDirection = axis / axisLength;

            // 形の全体の「中」の判定（線分の最も近い点からの距離 < 半径）
            const Vector3 toOrigin = ray.GetOrigin() - segmentStart;
            const float originAlongAxis = toOrigin.Dot(axisDirection);
            const float closestAlongAxis = std::clamp(originAlongAxis, 0.0f, axisLength);
            if ((toOrigin - axisDirection * closestAlongAxis).LengthSquared() < radius * radius) {
                return std::nullopt;
            }

            // 無限の円柱: 線分の軸に直交する成分だけで 2 次式を解く
            const Vector3 originPerpendicular = toOrigin - axisDirection * originAlongAxis;
            const float directionAlongAxis = ray.GetDirection().Dot(axisDirection);
            const Vector3 directionPerpendicular = ray.GetDirection() - axisDirection * directionAlongAxis;
            const float a = directionPerpendicular.LengthSquared();
            const float c = originPerpendicular.LengthSquared() - radius * radius;
            std::optional<ShapeRaycastHit> bodyHit;
            if (c >= 0.0f) {
                // 始点が無限の円柱の外か面の上: 円柱に入らなければ、カプセルのどこにも当たらない（両端の球は円柱の中にある）
                if (!(a > 0.0f)) {
                    // 軸に平行。円柱の外か、面の上で胴の高さから始まるなら当たらない（箱の面の上を平行に進む組と同じ）。面の上で帽子の先から
                    // 始まるなら、端の球の赤道に接するので、両端の球を調べる
                    if (c > 0.0f || (originAlongAxis > 0.0f && originAlongAxis < axisLength)) {
                        return std::nullopt;
                    }
                }
                else {
                    // 判別式 b² − a c は、ラグランジュの恒等式で a r² − |dp × op|² と同じ（大きな数どうしを引かない）
                    const float b = directionPerpendicular.Dot(originPerpendicular);
                    const float discriminant = a * radius * radius - directionPerpendicular.Cross(originPerpendicular).LengthSquared();
                    float entry = 0.0f;
                    float exit = 0.0f;
                    if (!TrySolveQuadratic(a, b, c, discriminant, entry, exit) || !IsUsableEntry(entry, maxDistance)) {
                        return std::nullopt;
                    }
                    const float entryAlongAxis = originAlongAxis + directionAlongAxis * entry;
                    if (entryAlongAxis >= 0.0f && entryAlongAxis <= axisLength) {
                        const Vector3 point = ray.GetPoint(entry);
                        const Vector3 onAxis = segmentStart + axisDirection * entryAlongAxis;
                        return ShapeRaycastHit{ point, ToNormal(point - onAxis, ray), entry }; // 胴（円柱に入る所がカプセルに入る所）
                    }
                    // 円柱に入る所が線分の外（帽子の側）: 両端の球を調べる
                }
            }
            // 始点が円柱の中でカプセルの外（帽子の真上など）か、円柱に入る所が帽子の側: 両端の球の近い方
            const std::optional<ShapeRaycastHit> startHit = TryRaycastSphere(ray, segmentStart, radius, maxDistance);
            const std::optional<ShapeRaycastHit> endHit = TryRaycastSphere(ray, segmentEnd, radius, maxDistance);
            if (startHit.has_value() && endHit.has_value()) {
                return startHit->m_distance <= endHit->m_distance ? startHit : endHit;
            }
            return startHit.has_value() ? startHit : endHit;
        }

        /// @brief レイと向きのある箱。始点が中なら空。
        /// @note  3 軸との内積で始点と向きを箱の空間へ移し（長さは変わらないので距離はワールドのまま）、軸ごとのスラブ（向かい合う 2 つの面の間）に
        ///        入る距離の最大と出る距離の最小から、箱に入る所を求める。
        [[nodiscard]] std::optional<ShapeRaycastHit> TryRaycastBox(const Ray& ray, const CollisionShape& box, float maxDistance) {
            const std::array<Vector3, 3> axes = { box.m_axisX, box.m_axisY, box.m_axisZ };
            const std::array<float, 3> halfExtents = { box.m_halfExtents.x, box.m_halfExtents.y, box.m_halfExtents.z };
            const Vector3 toOrigin = ray.GetOrigin() - box.m_center;
            std::array<float, 3> localOrigin{};
            std::array<float, 3> localDirection{};
            bool isInside = true;
            for (std::size_t i = 0; i < 3; ++i) {
                if (!(halfExtents[i] > 0.0f)) {
                    return std::nullopt;
                }
                localOrigin[i] = toOrigin.Dot(axes[i]);
                localDirection[i] = ray.GetDirection().Dot(axes[i]);
                isInside = isInside && std::fabs(localOrigin[i]) < halfExtents[i];
            }
            if (isInside) {
                return std::nullopt;
            }

            // スラブ: 軸ごとの入る距離の最大が入る所、出る距離の最小が出る所
            float entry = -std::numeric_limits<float>::infinity();
            float exit = std::numeric_limits<float>::infinity();
            int entryAxis = -1;
            for (std::size_t i = 0; i < 3; ++i) {
                if (std::fabs(localDirection[i]) < kParallelThreshold) {
                    if (localOrigin[i] < -halfExtents[i] || localOrigin[i] > halfExtents[i]) {
                        return std::nullopt; // 平行で、そのスラブの外
                    }
                    continue;
                }
                const float inverse = 1.0f / localDirection[i];
                float near = (-halfExtents[i] - localOrigin[i]) * inverse;
                float far = (halfExtents[i] - localOrigin[i]) * inverse;
                if (near > far) {
                    std::swap(near, far);
                }
                if (near > entry) {
                    entry = near;
                    entryAxis = static_cast<int>(i);
                }
                exit = std::min(exit, far);
            }
            if (entryAxis < 0 || entry > exit || exit < 0.0f || !IsUsableEntry(entry, maxDistance)) {
                return std::nullopt; // 外れる、後ろ、面の上で外向き、届かない
            }
            const Vector3 normal = localDirection[static_cast<std::size_t>(entryAxis)] < 0.0f ? axes[static_cast<std::size_t>(entryAxis)] : -axes[static_cast<std::size_t>(entryAxis)];
            return ShapeRaycastHit{ ray.GetPoint(entry), normal, entry };
        }
    } // namespace

    std::optional<ShapeRaycastHit> TryRaycastShape(const Ray& ray, const CollisionShape& shape, float maxDistance) {
        const bool isDistanceValid = maxDistance >= 0.0f; // NaN は false になる。+inf は通す
        ENGINE_ASSERT(isDistanceValid, "maxDistance must be 0 or more (NaN is not allowed).");
        if (!isDistanceValid || !ray.IsValid()) {
            return std::nullopt;
        }
        switch (shape.m_type) {
        case CollisionShapeType::Sphere:
            return TryRaycastSphere(ray, shape.m_center, shape.m_radius, maxDistance);
        case CollisionShapeType::Box:
            return TryRaycastBox(ray, shape, maxDistance);
        case CollisionShapeType::Capsule:
            return TryRaycastCapsule(ray, shape.m_segmentStart, shape.m_segmentEnd, shape.m_radius, maxDistance);
        }
        return std::nullopt;
    }
} // namespace Engine
