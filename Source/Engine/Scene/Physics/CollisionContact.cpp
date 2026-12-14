#include "Engine/Scene/Physics/CollisionContact.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <utility>

namespace Engine {
    namespace {
        /// @brief 形の大きさに対して、距離を 0 とみなす割合（大きさ × この値 以下の距離では、その距離から離す向きを決めない）。
        constexpr float kRelativeEpsilon = 1.0e-6f;

        /// @brief 2 つの向きを平行とみなす値（外積の長さの 2 乗 = sin の 2 乗。sin が 0.001 未満なら平行）。GetPerpendicular で使う。
        constexpr float kParallelEpsilon = 1.0e-6f;

        /// @brief 線分の最も近い点を外積から求め、外積の向きを法線に使う値（sin の 2 乗。sin が 0.0001 より大きければ使う）。
        /// @note  float で求めた外積の向きの誤差は約 1e-7 / sin。外積から求めた最も近い点の位置の誤差も、この範囲なら小さい。
        constexpr float kCrossAxisSinSquaredEpsilon = 1.0e-8f;

        /// @brief 丸めの誤差なしに求めた外積の軸を、平行とみなして使わない値（sin の 2 乗。sin が 0.000001 以下なら使わない）。
        /// @note  箱のローカルの軸との外積や、double で求めた外積に使う。使わなかった軸で押し出しが増えても、長さ × sin より小さい。
        constexpr float kExactAxisSinSquaredEpsilon = 1.0e-12f;

        /// @brief 箱の軸が向きに直交しているとみなす値（内積の絶対値）。接触点を面や辺の真ん中にするのに使う。
        constexpr float kFeatureEpsilon = 1.0e-3f;

        /// @brief 分離軸の判定で、辺と辺の軸より面の軸を選びやすくする割合（ほぼ同じ深さなら面の軸を使い、法線を安定させる）。
        constexpr float kEdgeAxisBias = 1.0e-3f;

        /// @brief 線分と箱の最も近い位置を二分探索する回数（float で表せる t の細かさより多く回す）。
        constexpr int kBisectionIterations = 40;

        /// @brief 接触点を 2 つの箱の中に寄せるときに、2 つの箱に交互に収める回数の上限（PullIntoBoxes）。
        constexpr int kPullIterations = 64;

        /// @brief 距離を 0 とみなす、座標の大きさに対する float の丸めの幅の倍数（原点から遠いと、座標の丸めの誤差が距離より大きくなるため）。
        constexpr float kRoundingUlps = 8.0f;

        [[nodiscard]] std::array<Vector3, 3> GetBoxAxes(const CollisionShape& box) { return { box.m_axisX, box.m_axisY, box.m_axisZ }; }

        [[nodiscard]] std::array<float, 3> GetBoxHalfExtents(const CollisionShape& box) {
            return { box.m_halfExtents.x, box.m_halfExtents.y, box.m_halfExtents.z };
        }

        [[nodiscard]] float GetMaxHalfExtent(const CollisionShape& box) { return std::max({ box.m_halfExtents.x, box.m_halfExtents.y, box.m_halfExtents.z }); }

        /// @brief 点 points の座標の絶対値の最大に対する、float の丸めの幅（kRoundingUlps 倍）。これ以下の距離は、丸めの誤差と区別できない。
        [[nodiscard]] float GetRoundingDistance(std::initializer_list<Vector3> points) {
            float largest = 0.0f;
            for (const Vector3& point : points) {
                largest = std::max({ largest, std::fabs(point.x), std::fabs(point.y), std::fabs(point.z) });
            }
            return kRoundingUlps * std::numeric_limits<float>::epsilon() * largest;
        }

        /// @brief ワールドの点 point を、箱のローカルの座標にする。
        [[nodiscard]] Vector3 ToBoxLocal(const CollisionShape& box, const Vector3& point) {
            const Vector3 offset = point - box.m_center;
            return { offset.Dot(box.m_axisX), offset.Dot(box.m_axisY), offset.Dot(box.m_axisZ) };
        }

        /// @brief 箱のローカルの向き direction を、ワールドの向きにする。
        [[nodiscard]] Vector3 BoxLocalToWorldDirection(const CollisionShape& box, const Vector3& direction) {
            return box.m_axisX * direction.x + box.m_axisY * direction.y + box.m_axisZ * direction.z;
        }

        /// @brief 箱のローカルの座標 local を、ワールドの点にする。
        [[nodiscard]] Vector3 FromBoxLocal(const CollisionShape& box, const Vector3& local) { return box.m_center + BoxLocalToWorldDirection(box, local); }

        /// @brief 箱のローカルの座標 local を、箱の中（表面を含む）に収める。
        [[nodiscard]] Vector3 ClampToBoxLocal(const CollisionShape& box, const Vector3& local) {
            return {
                std::clamp(local.x, -box.m_halfExtents.x, box.m_halfExtents.x),
                std::clamp(local.y, -box.m_halfExtents.y, box.m_halfExtents.y),
                std::clamp(local.z, -box.m_halfExtents.z, box.m_halfExtents.z),
            };
        }

        /// @brief 点 point に最も近い、箱の中（表面を含む）の点。
        [[nodiscard]] Vector3 ClosestPointOnBox(const CollisionShape& box, const Vector3& point) {
            return FromBoxLocal(box, ClampToBoxLocal(box, ToBoxLocal(box, point)));
        }

        /// @brief 箱の、向き direction（長さ 1）の厚み（その向きに最も出ている部分（面・辺・頂点）から、逆の向きに箱の中を通る長さ）。
        /// @note  最も出ている部分のどの点から測っても、同じ長さになる。
        [[nodiscard]] float GetBoxThickness(const CollisionShape& box, const Vector3& direction) {
            const std::array<Vector3, 3> axes = GetBoxAxes(box);
            const std::array<float, 3> halfExtents = GetBoxHalfExtents(box);
            float thickness = std::numeric_limits<float>::max();
            for (std::size_t i = 0; i < 3; ++i) {
                const float alignment = std::fabs(axes[i].Dot(direction));
                if (alignment > 0.0f) {
                    thickness = std::min(thickness, 2.0f * halfExtents[i] / alignment);
                }
            }
            return thickness;
        }

        /// @brief 長さの 2 乗が lengthSquared の線分を、点として扱うか（長さがほぼ 0 のときだけ。形の大きさによらない）。
        [[nodiscard]] bool IsPointSegment(float lengthSquared) { return !(lengthSquared > std::numeric_limits<float>::min()); }

        /// @brief direction に直交する、長さ 1 の向き（上（+Y）が直交していれば上。そうでなければ、上か右（+X）の直交する成分）。
        [[nodiscard]] Vector3 GetPerpendicular(const Vector3& direction) {
            const float lengthSquared = direction.LengthSquared();
            if (IsPointSegment(lengthSquared)) {
                return Vector3::Up();
            }
            for (const Vector3& candidate : { Vector3::Up(), Vector3::Right() }) {
                const Vector3 perpendicular = candidate - direction * (candidate.Dot(direction) / lengthSquared);
                if (perpendicular.LengthSquared() > kParallelEpsilon) {
                    return perpendicular.Normalized();
                }
            }
            return Vector3::Up();
        }

        /// @brief offset から、線分 segment（長さの 2 乗が lengthSquared。点でない）の向きの成分を除く。
        /// @note  最も近い点が線分の内側にあるとき、本当の差は線分に直交するので、丸めの誤差で入った線分の向きの成分を除くのに使う。
        [[nodiscard]] Vector3 RemoveAlongSegment(const Vector3& offset, const Vector3& segment, float lengthSquared) {
            return offset - segment * (offset.Dot(segment) / lengthSquared);
        }

        /// @brief 2 つの線分の、互いに最も近い点の組と、それぞれの線分の上の位置（0 ～ 1）。
        struct SegmentClosestPoints final {
            Vector3 m_onFirst;
            Vector3 m_onSecond;
            float m_firstRatio = 0.0f;
            float m_secondRatio = 0.0f;
            bool m_isCrossing = false;    ///< どちらの線分も点でなく、平行に近くもない（外積から求めた。2 本の直線の最も近い点の組）
            bool m_isLineMinimum = false; ///< 平行に近い線分で、2 本の直線の最も近い位置が、重なっている区間の内側にあった（その位置を使った）
        };

        /// @brief 線分 [start1, end1] と線分 [start2, end2] の、互いに最も近い点の組。
        /// @note  線分どうしの最も近い点の定番の求め方に、平行に近いときの処理を足したもの。sin が 0.0001 より大きければ外積から求める。
        ///        平行に近いときは、重なっている区間の中で最も近い位置を使い、本当に平行なら区間の真ん中を使う（接触点が線分の端に寄らないように）。
        [[nodiscard]] SegmentClosestPoints GetClosestPointsOnSegments(const Vector3& start1, const Vector3& end1, const Vector3& start2,
            const Vector3& end2) {
            const Vector3 direction1 = end1 - start1;
            const Vector3 direction2 = end2 - start2;
            const Vector3 offset = start1 - start2;
            const float lengthSquared1 = direction1.Dot(direction1);
            const float lengthSquared2 = direction2.Dot(direction2);
            const float projection2 = direction2.Dot(offset);
            SegmentClosestPoints result;
            float s = 0.0f;
            float t = 0.0f;
            if (IsPointSegment(lengthSquared1) && IsPointSegment(lengthSquared2)) {
                // どちらも点
            }
            else if (IsPointSegment(lengthSquared1)) {
                t = std::clamp(projection2 / lengthSquared2, 0.0f, 1.0f);
            }
            else {
                const float projection1 = direction1.Dot(offset);
                if (IsPointSegment(lengthSquared2)) {
                    s = std::clamp(-projection1 / lengthSquared1, 0.0f, 1.0f);
                }
                else {
                    const float alignment = direction1.Dot(direction2);
                    const Vector3 cross = direction1.Cross(direction2);
                    const float crossLengthSquared = cross.LengthSquared();
                    if (crossLengthSquared > kCrossAxisSinSquaredEpsilon * lengthSquared1 * lengthSquared2) {
                        // 外積から求める（長さの 2 乗の積 - 内積の 2 乗 の引き算は、平行に近いと桁落ちするため）
                        result.m_isCrossing = true;
                        s = std::clamp((start2 - start1).Cross(direction2).Dot(cross) / crossLengthSquared, 0.0f, 1.0f);
                    }
                    else {
                        // 平行に近い: 線分 1 の点と、それを直線 2 に写した点の差は s の 1 次式なので、
                        // 線分 2 を写した区間 [from, to] の中で差が最も短くなる s を使う（差が変わらなければ真ん中）
                        const float from = std::clamp(-projection1 / lengthSquared1, 0.0f, 1.0f);
                        const float to = std::clamp((alignment - projection1) / lengthSquared1, 0.0f, 1.0f);
                        // 差は、始まりどうしの差から求める（原点から遠くても、座標の丸めの誤差が入らないように）
                        const auto gapAt = [&](float ratio) {
                            return offset + direction1 * ratio - direction2 * ((alignment * ratio + projection2) / lengthSquared2);
                        };
                        const Vector3 gapFrom = gapAt(from);
                        const Vector3 gapChange = gapAt(to) - gapFrom;
                        const float changeSquared = gapChange.LengthSquared();
                        float ratio = 0.5f;
                        if (changeSquared > kRelativeEpsilon * kRelativeEpsilon * lengthSquared1) {
                            const float unclampedRatio = -gapFrom.Dot(gapChange) / changeSquared;
                            // （線分 2 が逆向きなら to < from。向きによらず、区間の内側かで決める）
                            result.m_isLineMinimum = unclampedRatio > 0.0f && unclampedRatio < 1.0f && from != to;
                            ratio = std::clamp(unclampedRatio, 0.0f, 1.0f);
                        }
                        s = from + (to - from) * ratio;
                    }
                    t = (alignment * s + projection2) / lengthSquared2;
                    if (t < 0.0f) {
                        t = 0.0f;
                        s = std::clamp(-projection1 / lengthSquared1, 0.0f, 1.0f);
                    }
                    else if (t > 1.0f) {
                        t = 1.0f;
                        s = std::clamp((alignment - projection1) / lengthSquared1, 0.0f, 1.0f);
                    }
                }
            }
            result.m_onFirst = start1 + direction1 * s;
            result.m_onSecond = start2 + direction2 * t;
            result.m_firstRatio = s;
            result.m_secondRatio = t;
            return result;
        }

        /// @brief 法線の向きを逆にした接触（a と b を入れ替えて求めたものを、元の向きに戻す）。
        [[nodiscard]] std::optional<CollisionContact> Flipped(std::optional<CollisionContact> contact) {
            if (contact) {
                contact->m_normal = -contact->m_normal;
            }
            return contact;
        }

        /// @brief a の最も深い点から法線の向きに引いた線の上で、a と b が重なっている区間の真ん中の位置（a の最も深い点からの長さ）。
        /// @param penetration a の最も深い点から、b の最も深い点までの長さ
        /// @param thicknessA  その線の上で、a が a の最も深い点から法線の向きに続く長さ（短めに見積もってよい）
        /// @param thicknessB  その線の上で、b が b の最も深い点から法線の逆の向きに続く長さ（短めに見積もってよい）
        /// @return どちらの厚みも penetration 以上なら penetration / 2（最も深い点どうしの真ん中）
        /// @note  一方が他方の中に深く入っているときや、薄い形に深くめり込んでいるときに、接触点が重なっている部分の外に出ないようにする。
        ///        penetration が 2 つの厚みの和より大きいと、区間は空になる（その線の上では重ならない）。球とカプセルが絡む組では、
        ///        厚みが直径以上なので空にならない。箱どうしでは、呼ぶ側で両方の箱の中に寄せ直す（PullIntoBoxes）。
        [[nodiscard]] float GetOverlapMiddle(float penetration, float thicknessA, float thicknessB) {
            return (std::max(penetration - thicknessB, 0.0f) + std::min(penetration, thicknessA)) * 0.5f;
        }

        /// @brief 接触を作る。接触点は、a の最も深い点から法線の向きに引いた線の上で、a と b が重なっている区間の真ん中（GetOverlapMiddle）。
        /// @param normal       b から a へ向く法線（長さ 1）
        /// @param penetration  めり込みの量
        /// @param deepestOfA   a の、b に最も深く入っている点（ここから法線の向きに penetration 進んだ点が、b の最も深い点）
        /// @param thicknessA   a の、法線の向きの厚み（短めに見積もってよい）
        /// @param thicknessB   b の、法線の向きの厚み（短めに見積もってよい）
        /// @return 作った接触
        [[nodiscard]] CollisionContact MakeContact(const Vector3& normal, float penetration, const Vector3& deepestOfA, float thicknessA, float thicknessB) {
            CollisionContact contact;
            contact.m_normal = normal;
            contact.m_penetration = penetration;
            contact.m_point = deepestOfA + normal * GetOverlapMiddle(penetration, thicknessA, thicknessB);
            return contact;
        }

        /// @brief 球 a と球 b の接触（カプセルの線分の上の点を中心にした球にも使う。カプセルの厚みは直径以上なので、直径を厚みにする）。
        /// @param centerA        a の中心（接触点を決めるのに使う）
        /// @param offset         a の中心 - b の中心（原点から遠くても精度が落ちないように、呼ぶ側が近い点どうしの差から求めて渡す）
        /// @param fallbackNormal 中心が重なって向きが決まらないときに使う法線（長さ 1）
        /// @param zeroDistance   これ以下の距離も 0 とみなす（丸めの誤差の向きを法線にしないように。既定は形の大きさに対する割合だけ）
        [[nodiscard]] std::optional<CollisionContact> TryGetSphereSphereContact(const Vector3& centerA, const Vector3& offset, float radiusA, float radiusB,
            const Vector3& fallbackNormal, float zeroDistance = 0.0f) {
            const float distanceSquared = offset.LengthSquared();
            const float radiusSum = radiusA + radiusB;
            if (!(distanceSquared < radiusSum * radiusSum)) {
                return std::nullopt;
            }
            const float distance = std::sqrt(distanceSquared);
            if (distance > std::max(kRelativeEpsilon * radiusSum, zeroDistance)) {
                const Vector3 normal = offset / distance;
                return MakeContact(normal, radiusSum - distance, centerA - normal * radiusA, 2.0f * radiusA, 2.0f * radiusB);
            }
            // 距離が 0 とみなせるほど短い: 向きは fallbackNormal にし、めり込みは、その向きに離すのに要る長さにする
            // （差の fallbackNormal の向きの成分の分だけ変わる。差はごく短いので、変わる量もごく小さいが、そのぶん離れ残らないように）
            const float penetration = radiusSum - offset.Dot(fallbackNormal);
            return MakeContact(fallbackNormal, penetration, centerA - fallbackNormal * radiusA, 2.0f * radiusA, 2.0f * radiusB);
        }

        /// @brief 球 a（中心 center、半径 radius）とカプセル b の接触。
        [[nodiscard]] std::optional<CollisionContact> TryGetSphereCapsuleContact(const Vector3& center, float radius, const CollisionShape& capsule) {
            // 線分の始まりからの差だけで計算する（原点から遠い座標どうしを足し引きし直して、丸めの誤差が入らないように）
            const Vector3 segment = capsule.m_segmentEnd - capsule.m_segmentStart;
            const Vector3 fromStart = center - capsule.m_segmentStart;
            const float lengthSquared = segment.LengthSquared();
            const float ratio = IsPointSegment(lengthSquared) ? 0.0f : std::clamp(fromStart.Dot(segment) / lengthSquared, 0.0f, 1.0f);
            Vector3 offset = fromStart - segment * ratio;
            if (ratio > 0.0f && ratio < 1.0f) {
                // 最も近い点が線分の内側: 本当の差は線分に直交するので、丸めの誤差で入った線分の向きの成分を除く
                // （中心が線分のすぐ近くにあるとき、その誤差で法線が線分の向きに傾かないように）
                offset = RemoveAlongSegment(offset, segment, lengthSquared);
            }
            // 中心が線分の上にあって向きが決まらないときは、線分に直交する向きにする
            return TryGetSphereSphereContact(center, offset, radius, capsule.m_radius, GetPerpendicular(segment));
        }

        /// @brief カプセル a とカプセル b の接触。
        [[nodiscard]] std::optional<CollisionContact> TryGetCapsuleCapsuleContact(const CollisionShape& a, const CollisionShape& b) {
            const SegmentClosestPoints closest = GetClosestPointsOnSegments(a.m_segmentStart, a.m_segmentEnd, b.m_segmentStart, b.m_segmentEnd);
            const Vector3 directionA = a.m_segmentEnd - a.m_segmentStart;
            const Vector3 directionB = b.m_segmentEnd - b.m_segmentStart;
            const float lengthSquaredA = directionA.LengthSquared();
            const float lengthSquaredB = directionB.LengthSquared();
            const Vector3 centerOffset = a.m_center - b.m_center;
            const float radiusSum = a.m_radius + b.m_radius;
            const bool isInteriorA = closest.m_firstRatio > 0.0f && closest.m_firstRatio < 1.0f;
            const bool isInteriorB = closest.m_secondRatio > 0.0f && closest.m_secondRatio < 1.0f;
            // 最も近い点どうしの差は、始まりどうしの差と線分の上の位置から求める（原点から遠くても精度が落ちないように）
            Vector3 offset = (a.m_segmentStart - b.m_segmentStart) + directionA * closest.m_firstRatio - directionB * closest.m_secondRatio;

            // 外積の向きを法線に使うのは、2 本の直線の最も近い点の組を使ったときだけ（そのときだけ、差が外積の向きになる）。
            // 外積は、float の端の点から double で求める（平行に近くても、丸めで向きがずれないように）
            const Vector3& startA = a.m_segmentStart;
            const Vector3& endA = a.m_segmentEnd;
            const Vector3& startB = b.m_segmentStart;
            const Vector3& endB = b.m_segmentEnd;
            const double directionAX = static_cast<double>(endA.x) - startA.x;
            const double directionAY = static_cast<double>(endA.y) - startA.y;
            const double directionAZ = static_cast<double>(endA.z) - startA.z;
            const double directionBX = static_cast<double>(endB.x) - startB.x;
            const double directionBY = static_cast<double>(endB.y) - startB.y;
            const double directionBZ = static_cast<double>(endB.z) - startB.z;
            const double crossX = directionAY * directionBZ - directionAZ * directionBY;
            const double crossY = directionAZ * directionBX - directionAX * directionBZ;
            const double crossZ = directionAX * directionBY - directionAY * directionBX;
            const double crossLengthSquared = crossX * crossX + crossY * crossY + crossZ * crossZ;
            const double lengthProduct = (directionAX * directionAX + directionAY * directionAY + directionAZ * directionAZ) *
                (directionBX * directionBX + directionBY * directionBY + directionBZ * directionBZ);
            // 外積の向きが決まるか（平行でない）。最も近い点が重なって向きが決まらないときの法線にも使う
            const bool hasExactCrossAxis = crossLengthSquared > static_cast<double>(kExactAxisSinSquaredEpsilon) * lengthProduct;
            const bool hasCrossAxis = closest.m_isCrossing || (closest.m_isLineMinimum && hasExactCrossAxis);
            Vector3 crossAxis = Vector3::Up();
            if (hasCrossAxis || hasExactCrossAxis) {
                const double inverseLength = 1.0 / std::sqrt(crossLengthSquared);
                crossAxis = Vector3(static_cast<float>(crossX * inverseLength), static_cast<float>(crossY * inverseLength),
                    static_cast<float>(crossZ * inverseLength));
            }

            if (hasCrossAxis && isInteriorA && isInteriorB) {
                // 最も近い点がどちらも線分の内側: 2 本の直線の最も近い点を結ぶ向きは外積の向きなので、
                // 向きは外積から、距離は最も近い点どうしの差を外積の向きに写して求める（最も近い点の位置の丸めの誤差に左右されない）
                const float signedDistance = offset.Dot(crossAxis);
                const float distance = std::fabs(signedDistance);
                if (!(distance < radiusSum)) {
                    return std::nullopt;
                }
                Vector3 normal = signedDistance >= 0.0f ? crossAxis : -crossAxis;
                if (distance <= kRelativeEpsilon * radiusSum && centerOffset.Dot(crossAxis) != 0.0f) {
                    // 交わっているときは、形の中心の差の向きに合わせる
                    normal = centerOffset.Dot(crossAxis) > 0.0f ? crossAxis : -crossAxis;
                }
                return MakeContact(normal, radiusSum - distance, closest.m_onFirst - normal * a.m_radius, 2.0f * a.m_radius, 2.0f * b.m_radius);
            }

            // 最も近い点が重なって向きが決まらないとき（平行な線分が重なる、端が接する）は、線分に直交する向きにする
            Vector3 fallbackNormal = Vector3::Up();
            if (hasCrossAxis || hasExactCrossAxis) {
                fallbackNormal = crossAxis;
            }
            else {
                const Vector3 direction = IsPointSegment(lengthSquaredA) ? directionB : directionA;
                const float directionLengthSquared = direction.LengthSquared();
                fallbackNormal = GetPerpendicular(direction);
                if (!IsPointSegment(directionLengthSquared)) {
                    // 中心の差の、線分に直交する成分（2 回除く。1 回目は、線分の向きの大きな成分の丸めの誤差が残るため）
                    const Vector3 perpendicularOffset =
                        RemoveAlongSegment(RemoveAlongSegment(centerOffset, direction, directionLengthSquared), direction, directionLengthSquared);
                    const float perpendicularLengthSquared = perpendicularOffset.LengthSquared();
                    if (perpendicularLengthSquared > kRelativeEpsilon * kRelativeEpsilon * radiusSum * radiusSum) {
                        fallbackNormal = perpendicularOffset / std::sqrt(perpendicularLengthSquared);
                    }
                }
            }
            if (fallbackNormal.Dot(centerOffset) < 0.0f) {
                fallbackNormal = -fallbackNormal;
            }
            // 最も近い点が線分の内側なら、本当の差はその線分に直交するので、丸めの誤差で入った線分の向きの成分を除く
            if (isInteriorA && !IsPointSegment(lengthSquaredA)) {
                offset = RemoveAlongSegment(offset, directionA, lengthSquaredA);
            }
            if (isInteriorB && !IsPointSegment(lengthSquaredB)) {
                offset = RemoveAlongSegment(offset, directionB, lengthSquaredB);
            }
            // 最も近い点どうしの距離が座標の丸めの幅以下なら、向きは決まらないとみなす（端が相手の線分のすぐ近くにあるときなど）
            const float roundingDistance = GetRoundingDistance({ startA, endA, startB, endB });
            return TryGetSphereSphereContact(closest.m_onFirst, offset, a.m_radius, b.m_radius, fallbackNormal, roundingDistance);
        }

        /// @brief 球 a（中心 center、半径 radius）と箱 b の接触。
        [[nodiscard]] std::optional<CollisionContact> TryGetSphereBoxContact(const Vector3& center, float radius, const CollisionShape& box) {
            // 箱の中にあるかは、箱のローカルの座標で決める（ワールドの座標と行き来すると、丸めの誤差で、中の点が外に出たように見えるため）
            const Vector3 local = ToBoxLocal(box, center);
            const Vector3 clamped = ClampToBoxLocal(box, local);
            const Vector3 localOffset = local - clamped;
            const float distanceSquared = localOffset.LengthSquared();
            const float epsilon = kRelativeEpsilon * std::max(radius, GetMaxHalfExtent(box));
            if (distanceSquared > epsilon * epsilon) {
                // 中心が箱の外: 箱の上の最も近い点（箱の、法線の向きに最も出ている部分の点）から離す
                if (!(distanceSquared < radius * radius)) {
                    return std::nullopt;
                }
                const float distance = std::sqrt(distanceSquared);
                const Vector3 normal = BoxLocalToWorldDirection(box, localOffset) / distance;
                return MakeContact(normal, radius - distance, center - normal * radius, 2.0f * radius, GetBoxThickness(box, normal));
            }
            // 中心が箱の中（か表面のすぐ近く）: 最も近い面から押し出す
            const std::array<Vector3, 3> axes = GetBoxAxes(box);
            const std::array<float, 3> halfExtents = GetBoxHalfExtents(box);
            const std::array<float, 3> coordinates = { local.x, local.y, local.z };
            std::size_t nearestAxis = 0;
            float nearestDepth = std::numeric_limits<float>::max();
            for (std::size_t i = 0; i < 3; ++i) {
                const float depth = halfExtents[i] - std::fabs(coordinates[i]);
                if (depth < nearestDepth) {
                    nearestDepth = depth;
                    nearestAxis = i;
                }
            }
            const Vector3 normal = axes[nearestAxis] * (coordinates[nearestAxis] >= 0.0f ? 1.0f : -1.0f);
            const float penetration = radius + nearestDepth;
            if (!(penetration > 0.0f)) {
                return std::nullopt;
            }
            return MakeContact(normal, penetration, center - normal * radius, 2.0f * radius, 2.0f * halfExtents[nearestAxis]);
        }

        /// @brief 分離軸の判定で、押し出しが最も短い軸を覚える。
        struct SeparatingAxisSearch final {
            float m_bestOverlap = std::numeric_limits<float>::max();
            Vector3 m_bestAxis = Vector3::Up();
            float m_bestDistance = 0.0f;
            int m_bestIndex = -1;
            float m_edgeTolerance = 0.0f; ///< 辺の軸を選ぶのに、それまでの軸より短くなければならない長さ（丸めの誤差ほどの差で、辺の軸を選ばないように）

            /// @brief 軸 axis（長さ 1）で重なりを確かめ、重なっていて、押し出しがそれまでの軸より短ければ覚える。
            /// @param distance   b から a への中心の差を axis に写した値
            /// @param extent     a と b をそれぞれ axis に写した長さの半分の和
            /// @param index      軸の番号（どの軸が選ばれたかを、接触点を決めるのに使う）
            /// @param isEdgeAxis 辺と辺（か辺と線分）の外積の軸か（面の軸より選ばれにくくする）
            /// @return 重なっていれば true。離れていれば false（この軸で分けられるので、形は重なっていない）
            [[nodiscard]] bool AddAxisIfOverlapping(const Vector3& axis, float distance, float extent, int index, bool isEdgeAxis) {
                const float overlap = extent - std::fabs(distance);
                if (!(overlap > 0.0f)) {
                    return false;
                }
                const bool isBetter = isEdgeAxis ? overlap * (1.0f + kEdgeAxisBias) + m_edgeTolerance < m_bestOverlap : overlap < m_bestOverlap;
                if (isBetter) {
                    m_bestOverlap = overlap;
                    m_bestAxis = axis;
                    m_bestDistance = distance;
                    m_bestIndex = index;
                }
                return true;
            }

            /// @brief b から a へ向く法線。
            [[nodiscard]] Vector3 GetNormal() const { return m_bestDistance >= 0.0f ? m_bestAxis : -m_bestAxis; }
        };

        /// @brief 箱のローカルの線分 localStart + localSegment × t（0 <= t <= 1）が、箱の中（表面を含む）を通る区間を求める（Liang-Barsky）。
        /// @param outEnter 通るときの、区間の始まりの t
        /// @param outExit  通るときの、区間の終わりの t
        /// @return 箱の中を通れば true
        [[nodiscard]] bool TryClipSegmentToBox(const CollisionShape& box, const Vector3& localStart, const Vector3& localSegment, float& outEnter,
            float& outExit) {
            const std::array<float, 3> starts = { localStart.x, localStart.y, localStart.z };
            const std::array<float, 3> directions = { localSegment.x, localSegment.y, localSegment.z };
            const std::array<float, 3> halfExtents = GetBoxHalfExtents(box);
            float enter = 0.0f;
            float exit = 1.0f;
            for (std::size_t i = 0; i < 3; ++i) {
                if (directions[i] == 0.0f) {
                    if (std::fabs(starts[i]) > halfExtents[i]) {
                        return false;
                    }
                    continue;
                }
                // （near / far は Windows のヘッダでマクロになっていることがあるので使わない）
                float slabEnter = (-halfExtents[i] - starts[i]) / directions[i];
                float slabExit = (halfExtents[i] - starts[i]) / directions[i];
                if (slabEnter > slabExit) {
                    std::swap(slabEnter, slabExit);
                }
                enter = std::max(enter, slabEnter);
                exit = std::min(exit, slabExit);
                if (enter > exit) {
                    return false;
                }
            }
            outEnter = enter;
            outExit = exit;
            return true;
        }

        /// @brief カプセル a と箱 b の接触。
        [[nodiscard]] std::optional<CollisionContact> TryGetCapsuleBoxContact(const CollisionShape& capsule, const CollisionShape& box) {
            // 箱のローカルの座標で調べる（箱の中にあるかを、丸めの誤差なしに決めるため）
            const Vector3 localStart = ToBoxLocal(box, capsule.m_segmentStart);
            const Vector3 localSegment = ToBoxLocal(box, capsule.m_segmentEnd) - localStart;
            const Vector3 worldSegment = capsule.m_segmentEnd - capsule.m_segmentStart;
            const float radius = capsule.m_radius;
            const float segmentLength = std::sqrt(localSegment.LengthSquared());
            // 線分が箱に触れているとみなす距離（形の大きさに対する割合か、座標の丸めの幅の大きいほう）
            const float epsilon = std::max(kRelativeEpsilon * std::max({ radius, GetMaxHalfExtent(box), segmentLength }),
                GetRoundingDistance({ capsule.m_segmentStart, capsule.m_segmentEnd, box.m_center }));

            float enter = 0.0f;
            float exit = 0.0f;
            if (!TryClipSegmentToBox(box, localStart, localSegment, enter, exit)) {
                // 線分が箱の外: 線分の点 t から箱の上の最も近い点への差
                const auto getOffset = [&](float t) {
                    const Vector3 point = localStart + localSegment * t;
                    return point - ClampToBoxLocal(box, point);
                };
                // 箱との距離の 2 乗 f(t) は t について凸なので、傾き g(t) = 差・線分 が負から正に変わる位置が、最も近い t
                // （傾きが 0 の区間（線分が箱の面や辺と平行に並ぶ）では、区間のどこでも距離は同じ）
                const auto getSlope = [&](float t) { return getOffset(t).Dot(localSegment); };
                float closestT = 0.0f;
                if (getSlope(0.0f) >= 0.0f) {
                    closestT = 0.0f;
                }
                else if (getSlope(1.0f) <= 0.0f) {
                    closestT = 1.0f;
                }
                else {
                    float low = 0.0f;
                    float high = 1.0f;
                    for (int i = 0; i < kBisectionIterations; ++i) {
                        const float middle = (low + high) * 0.5f;
                        if (getSlope(middle) < 0.0f) {
                            low = middle;
                        }
                        else {
                            high = middle;
                        }
                    }
                    closestT = (low + high) * 0.5f;
                }

                // 線分のうち、箱との距離の 2 乗が limitSquared 以下の区間（f が凸なので 1 つの区間。closestT を含む）の両端の t
                const auto findRangeWithin = [&](float limitSquared) {
                    const auto isWithin = [&](float t) { return getOffset(t).LengthSquared() <= limitSquared; };
                    const auto findBoundary = [&](float outside, float inside) {
                        for (int i = 0; i < kBisectionIterations; ++i) {
                            const float middle = (outside + inside) * 0.5f;
                            if (isWithin(middle)) {
                                inside = middle;
                            }
                            else {
                                outside = middle;
                            }
                        }
                        return inside;
                    };
                    const float first = isWithin(0.0f) ? 0.0f : findBoundary(0.0f, closestT);
                    const float last = isWithin(1.0f) ? 1.0f : findBoundary(1.0f, closestT);
                    return std::pair<float, float>(first, last);
                };

                const Vector3 closestOffset = getOffset(closestT);
                const float distanceSquared = closestOffset.LengthSquared();
                const float epsilonSquared = epsilon * epsilon;
                if (distanceSquared > epsilonSquared) {
                    // 最も近い点どうしから離す
                    const float radiusSquared = radius * radius;
                    if (!(distanceSquared < radiusSquared)) {
                        return std::nullopt;
                    }
                    const float distance = std::sqrt(distanceSquared);
                    // 最も近い t が線分の内側なら、本当の差は線分に直交する（f の傾きが 0）ので、法線は差の線分に直交する成分から求める
                    // （丸めの誤差で入った線分の向きの成分で、法線が傾かないように。距離とめり込みは差の長さのまま）
                    Vector3 normalOffset = closestOffset;
                    const float segmentLengthSquared = localSegment.LengthSquared();
                    if (closestT > 0.0f && closestT < 1.0f && !IsPointSegment(segmentLengthSquared)) {
                        const Vector3 perpendicular = RemoveAlongSegment(closestOffset, localSegment, segmentLengthSquared);
                        if (perpendicular.LengthSquared() > 0.0f) {
                            normalOffset = perpendicular;
                        }
                    }
                    CollisionContact contact;
                    contact.m_normal = BoxLocalToWorldDirection(box, normalOffset) / std::sqrt(normalOffset.LengthSquared());
                    contact.m_penetration = radius - distance;

                    // 接触点: 線分のうち箱との距離が半径以下の区間の真ん中の t で、カプセルと箱が重なっている部分の真ん中
                    // （線分が面と平行に並んでいるときも、接触点が線分の端に寄らないように）
                    const auto [firstT, lastT] = findRangeWithin(radiusSquared);
                    const float middleT = (firstT + lastT) * 0.5f;
                    const Vector3 middleOffset = getOffset(middleT);
                    const float middleDistance = std::sqrt(middleOffset.LengthSquared());
                    // 真ん中の t の距離は、最も近い t の距離以上なので、ふつうは向きが決まる
                    const Vector3 middleNormal = middleDistance > 0.0f ? BoxLocalToWorldDirection(box, middleOffset) / middleDistance : contact.m_normal;
                    const Vector3 deepest = capsule.m_segmentStart + worldSegment * middleT - middleNormal * radius;
                    contact.m_point = deepest + middleNormal * GetOverlapMiddle(radius - middleDistance, 2.0f * radius, GetBoxThickness(box, middleNormal));
                    return contact;
                }
                // 線分が箱の表面にほとんど触れている: 箱に入っているときと同じく、分離軸で求める。
                // 触れている区間（距離が epsilon 以下）を、箱の中を通る区間の代わりにする（面に沿って触れていれば、接触点を区間の真ん中にする）
                const auto [firstT, lastT] = findRangeWithin(epsilonSquared);
                enter = firstT;
                exit = lastT;
            }

            // 線分が箱に入っている: 箱の面の 3 軸と、線分と箱の辺の外積の 3 軸で、押し出しが最も短い向きを探す。
            // この 6 軸が、箱と線分を合わせた形（ミンコフスキー和）の面の向きのすべて。半径の分は、押し出しの長さに足す
            const std::array<float, 3> halfExtents = GetBoxHalfExtents(box);
            const Vector3 localCenter = localStart + localSegment * 0.5f;
            const Vector3 localHalfSegment = localSegment * 0.5f;
            SeparatingAxisSearch search;
            const auto testAxis = [&](const Vector3& axis, int index, bool isEdgeAxis) {
                const float extent = halfExtents[0] * std::fabs(axis.x) + halfExtents[1] * std::fabs(axis.y) + halfExtents[2] * std::fabs(axis.z) +
                    std::fabs(localHalfSegment.Dot(axis)) + radius;
                return search.AddAxisIfOverlapping(axis, localCenter.Dot(axis), extent, index, isEdgeAxis);
            };
            const std::array<Vector3, 3> localAxes = { Vector3::Right(), Vector3::Up(), Vector3::Forward() };
            for (int i = 0; i < 3; ++i) {
                if (!testAxis(localAxes[static_cast<std::size_t>(i)], i, false)) {
                    return std::nullopt;
                }
            }
            // 外積の軸は、線分とローカルの軸の外積なので、丸めの誤差なしに求まる（平行にとても近くても使う）
            const float halfLengthSquared = localHalfSegment.LengthSquared();
            for (int i = 0; i < 3; ++i) {
                const Vector3 cross = localHalfSegment.Cross(localAxes[static_cast<std::size_t>(i)]);
                const float crossLengthSquared = cross.LengthSquared();
                if (crossLengthSquared > kExactAxisSinSquaredEpsilon * halfLengthSquared && crossLengthSquared > std::numeric_limits<float>::min()) {
                    if (!testAxis(cross / std::sqrt(crossLengthSquared), 3 + i, true)) {
                        return std::nullopt;
                    }
                }
            }
            const Vector3 localNormal = search.GetNormal();
            const Vector3 normal = BoxLocalToWorldDirection(box, localNormal);
            // 箱の中を通る区間 [enter, exit] のうち、箱に最も深く入っている線分の点（両端が同じ深さなら真ん中）
            const float depthChange = localSegment.Dot(localNormal) * (exit - enter);
            float deepestT = (enter + exit) * 0.5f;
            if (std::fabs(depthChange) > epsilon) {
                deepestT = depthChange > 0.0f ? enter : exit;
            }
            // 接触点: その点を通る法線の向きのカプセルの直径（カプセルの中にある）のうち、箱の中にある部分の真ん中
            // （線分が箱を突き抜けていても、重なっている部分の中にする。その点は箱の中なので、ふつうは直径が箱と交わる。
            // 交わらないのは、表面に触れているだけのときか、半径が 0 のときで、そのときは直径の真ん中（線分の点）にする）
            const Vector3 localDeepest = localStart + localSegment * deepestT - localNormal * radius;
            float lineEnter = 0.0f;
            float lineExit = 1.0f;
            const float lineMiddle = TryClipSegmentToBox(box, localDeepest, localNormal * (2.0f * radius), lineEnter, lineExit) ? (lineEnter + lineExit) * 0.5f : 0.5f;
            CollisionContact contact;
            contact.m_normal = normal;
            contact.m_penetration = search.m_bestOverlap;
            contact.m_point = capsule.m_segmentStart + worldSegment * deepestT + normal * (2.0f * radius * lineMiddle - radius);
            return contact;
        }

        /// @brief 箱の中心から、向き direction（長さ 1）に最も出ている部分（面・辺・頂点）の中心への差。
        /// @note  direction とほぼ直交する軸（内積の絶対値が kFeatureEpsilon 以下）の向きには、真ん中を使う（面や辺の真ん中にする）。
        [[nodiscard]] Vector3 GetSupportOffset(const CollisionShape& box, const Vector3& direction) {
            const std::array<Vector3, 3> axes = GetBoxAxes(box);
            const std::array<float, 3> halfExtents = GetBoxHalfExtents(box);
            Vector3 offset;
            for (std::size_t i = 0; i < 3; ++i) {
                const float alignment = axes[i].Dot(direction);
                if (std::fabs(alignment) > kFeatureEpsilon) {
                    offset += axes[i] * (alignment > 0.0f ? halfExtents[i] : -halfExtents[i]);
                }
            }
            return offset;
        }

        /// @brief 箱の、軸 edgeAxis の向きの辺のうち、向き direction に最も出ている辺の中心。
        /// @param towards 残りの軸が direction とちょうど直交するとき、どちらの辺にするかを決める点（その点に近い側の辺にする）
        /// @note  残りの 2 軸は、direction との内積がとても小さくても、符号で辺を選ぶ
        ///        （真ん中を使うと、辺ではなく面の真ん中の線になり、接触点が重なっている部分から離れるため）。
        [[nodiscard]] Vector3 GetSupportEdgeCenter(const CollisionShape& box, std::size_t edgeAxis, const Vector3& direction, const Vector3& towards) {
            const std::array<Vector3, 3> axes = GetBoxAxes(box);
            const std::array<float, 3> halfExtents = GetBoxHalfExtents(box);
            Vector3 point = box.m_center;
            for (std::size_t i = 0; i < 3; ++i) {
                if (i == edgeAxis) {
                    continue;
                }
                float alignment = axes[i].Dot(direction);
                if (alignment == 0.0f) {
                    alignment = axes[i].Dot(towards - box.m_center);
                }
                point += axes[i] * (alignment >= 0.0f ? halfExtents[i] : -halfExtents[i]);
            }
            return point;
        }

        /// @brief 面の範囲で切り取る点の並び（箱の面の 4 点を 4 本の辺で切ると、最大で 8 点になる）。
        struct ClipPolygon final {
            std::array<Vector3, 8> m_points;
            int m_count = 0;
        };

        /// @brief polygon を、getDistance(点) <= 0 の側に切り取る（1 点・2 点（線分）・3 点以上（多角形。Sutherland-Hodgman））。
        template <class TGetDistance>
        [[nodiscard]] ClipPolygon ClipByPlane(const ClipPolygon& polygon, TGetDistance getDistance) {
            ClipPolygon result;
            const auto add = [&result](const Vector3& point) {
                if (result.m_count < static_cast<int>(result.m_points.size())) {
                    result.m_points[static_cast<std::size_t>(result.m_count++)] = point;
                }
            };
            const auto intersect = [](const Vector3& from, float fromDistance, const Vector3& to, float toDistance) {
                return from + (to - from) * (fromDistance / (fromDistance - toDistance));
            };
            if (polygon.m_count == 1) {
                if (getDistance(polygon.m_points[0]) <= 0.0f) {
                    add(polygon.m_points[0]);
                }
            }
            else if (polygon.m_count == 2) {
                const Vector3& from = polygon.m_points[0];
                const Vector3& to = polygon.m_points[1];
                const float fromDistance = getDistance(from);
                const float toDistance = getDistance(to);
                if (fromDistance <= 0.0f) {
                    add(from);
                }
                if ((fromDistance <= 0.0f) != (toDistance <= 0.0f)) {
                    add(intersect(from, fromDistance, to, toDistance));
                }
                if (toDistance <= 0.0f) {
                    add(to);
                }
            }
            else {
                for (int i = 0; i < polygon.m_count; ++i) {
                    const Vector3& current = polygon.m_points[static_cast<std::size_t>(i)];
                    const Vector3& next = polygon.m_points[static_cast<std::size_t>((i + 1) % polygon.m_count)];
                    const float currentDistance = getDistance(current);
                    const float nextDistance = getDistance(next);
                    if (currentDistance <= 0.0f) {
                        add(current);
                    }
                    if ((currentDistance <= 0.0f) != (nextDistance <= 0.0f)) {
                        add(intersect(current, currentDistance, next, nextDistance));
                    }
                }
            }
            return result;
        }

        /// @brief 箱どうしで、面の軸が選ばれたときの接触点。
        /// @param reference       選ばれた面を持つ箱
        /// @param faceAxis        選ばれた面の軸の番号（0 ～ 2）
        /// @param referenceNormal reference から incident へ向く、選ばれた面の法線
        /// @param incident        もう一方の箱
        /// @note  incident の、reference に向かって最も出ている部分（頂点・辺・面）を reference の面の範囲に切り取り、
        ///        めり込んでいる点の平均から、reference の面へ向かって、重なっている区間の真ん中（GetOverlapMiddle）へ寄せた点。
        ///        計算は面の中心からの差で行う（原点から遠くても、切り取りの丸めの誤差が箱の大きさに比べて小さくなるように）。
        [[nodiscard]] Vector3 GetFaceContactPoint(const CollisionShape& reference, int faceAxis, const Vector3& referenceNormal, const CollisionShape& incident) {
            const std::array<Vector3, 3> referenceAxes = GetBoxAxes(reference);
            const std::array<float, 3> referenceHalfExtents = GetBoxHalfExtents(reference);
            const float faceHalfExtent = referenceHalfExtents[static_cast<std::size_t>(faceAxis)];
            const Vector3 faceCenter = reference.m_center + referenceNormal * faceHalfExtent;
            const std::size_t uIndex = static_cast<std::size_t>((faceAxis + 1) % 3);
            const std::size_t vIndex = static_cast<std::size_t>((faceAxis + 2) % 3);
            const Vector3 axisU = referenceAxes[uIndex];
            const Vector3 axisV = referenceAxes[vIndex];
            // 切り取る範囲の幅の下限（幅が 0 の面（大きさ 0 の軸を持つ箱の側面）でも、面と交わる線が残るように）
            const float minHalfWidth = kRelativeEpsilon * std::max(GetMaxHalfExtent(reference), GetMaxHalfExtent(incident));
            const float halfU = std::max(referenceHalfExtents[uIndex], minHalfWidth);
            const float halfV = std::max(referenceHalfExtents[vIndex], minHalfWidth);

            // incident の、reference に向かって最も出ている部分の頂点（1・2・4 点。面の中心からの差）
            const std::array<Vector3, 3> incidentAxes = GetBoxAxes(incident);
            const std::array<float, 3> incidentHalfExtents = GetBoxHalfExtents(incident);
            const Vector3 supportCenter = (incident.m_center - faceCenter) + GetSupportOffset(incident, -referenceNormal);
            std::array<Vector3, 2> spans;
            std::size_t spanCount = 0;
            for (std::size_t i = 0; i < 3 && spanCount < spans.size(); ++i) {
                if (std::fabs(incidentAxes[i].Dot(referenceNormal)) <= kFeatureEpsilon) {
                    spans[spanCount++] = incidentAxes[i] * incidentHalfExtents[i];
                }
            }
            ClipPolygon feature;
            if (spanCount == 0) {
                feature.m_points[0] = supportCenter;
                feature.m_count = 1;
            }
            else if (spanCount == 1) {
                feature.m_points[0] = supportCenter - spans[0];
                feature.m_points[1] = supportCenter + spans[0];
                feature.m_count = 2;
            }
            else {
                feature.m_points[0] = supportCenter + spans[0] + spans[1];
                feature.m_points[1] = supportCenter + spans[0] - spans[1];
                feature.m_points[2] = supportCenter - spans[0] - spans[1];
                feature.m_points[3] = supportCenter - spans[0] + spans[1];
                feature.m_count = 4;
            }

            // reference の面の 4 本の辺で切り取る
            ClipPolygon polygon = ClipByPlane(feature, [&](const Vector3& point) { return point.Dot(axisU) - halfU; });
            polygon = ClipByPlane(polygon, [&](const Vector3& point) { return -point.Dot(axisU) - halfU; });
            polygon = ClipByPlane(polygon, [&](const Vector3& point) { return point.Dot(axisV) - halfV; });
            polygon = ClipByPlane(polygon, [&](const Vector3& point) { return -point.Dot(axisV) - halfV; });
            if (polygon.m_count == 0) {
                // 何も残らなかったとき（出ている部分が面の範囲から外れているときや、丸めの誤差で消えたとき）:
                // 出ている部分の頂点を、reference の中に収めて使う（2 つの箱の中への寄せ直しは、呼ぶ側で行う）
                polygon = feature;
                for (int i = 0; i < polygon.m_count; ++i) {
                    Vector3& point = polygon.m_points[static_cast<std::size_t>(i)];
                    point = ClosestPointOnBox(reference, point + faceCenter) - faceCenter;
                }
            }

            // reference の面よりめり込んでいる点を平均する（無ければ残ったすべての点）
            Vector3 sum;
            int count = 0;
            for (int i = 0; i < polygon.m_count; ++i) {
                const Vector3& point = polygon.m_points[static_cast<std::size_t>(i)];
                if (point.Dot(referenceNormal) <= 0.0f) {
                    sum += point;
                    ++count;
                }
            }
            if (count == 0) {
                for (int i = 0; i < polygon.m_count; ++i) {
                    sum += polygon.m_points[static_cast<std::size_t>(i)];
                }
                count = polygon.m_count;
            }
            const Vector3 average = sum / static_cast<float>(count);
            // incident の最も深い点の平均から、reference の面へ向かって、重なっている区間の真ん中へ寄せる
            // （incident は平均から面の法線の向きに、reference は面から法線の逆の向きに続く）
            const float depth = -average.Dot(referenceNormal);
            return faceCenter + average + referenceNormal * GetOverlapMiddle(depth, GetBoxThickness(incident, referenceNormal), 2.0f * faceHalfExtent);
        }

        /// @brief 点の和と数（平均を求めるのに使う）。
        struct PointSum final {
            Vector3 m_sum;
            int m_count = 0;
        };

        /// @brief 箱 box の 12 本の辺を箱 other で切り取り、残った線分の両端（2 つの箱の共通部分の頂点）の和と数。
        [[nodiscard]] PointSum SumClippedEdgeEnds(const CollisionShape& box, const CollisionShape& other) {
            const std::array<Vector3, 3> axes = GetBoxAxes(box);
            const std::array<float, 3> halfExtents = GetBoxHalfExtents(box);
            const std::array<float, 3> otherHalfExtents = GetBoxHalfExtents(other);
            // box の中心と、中心から各面への差を、other のローカルの座標にする
            const Vector3 localCenter = ToBoxLocal(other, box.m_center);
            std::array<Vector3, 3> localHalfAxes;
            for (std::size_t i = 0; i < 3; ++i) {
                localHalfAxes[i] = Vector3(axes[i].Dot(other.m_axisX), axes[i].Dot(other.m_axisY), axes[i].Dot(other.m_axisZ)) * halfExtents[i];
            }
            PointSum result;
            for (std::size_t i = 0; i < 3; ++i) {
                const std::size_t j = (i + 1) % 3;
                const std::size_t k = (i + 2) % 3;
                for (const float signJ : { -1.0f, 1.0f }) {
                    for (const float signK : { -1.0f, 1.0f }) {
                        // 軸 i の向きの辺: middle + localHalfAxes[i] × t（-1 <= t <= 1）を、other の中に収まる区間に切り取る
                        const Vector3 middle = localCenter + localHalfAxes[j] * signJ + localHalfAxes[k] * signK;
                        const std::array<float, 3> starts = { middle.x, middle.y, middle.z };
                        const std::array<float, 3> directions = { localHalfAxes[i].x, localHalfAxes[i].y, localHalfAxes[i].z };
                        float tMin = -1.0f;
                        float tMax = 1.0f;
                        bool isInside = true;
                        for (std::size_t c = 0; c < 3 && isInside; ++c) {
                            if (std::fabs(directions[c]) <= std::numeric_limits<float>::min()) {
                                isInside = std::fabs(starts[c]) <= otherHalfExtents[c];
                                continue;
                            }
                            float slabEnter = (-otherHalfExtents[c] - starts[c]) / directions[c];
                            float slabExit = (otherHalfExtents[c] - starts[c]) / directions[c];
                            if (slabEnter > slabExit) {
                                std::swap(slabEnter, slabExit);
                            }
                            tMin = std::max(tMin, slabEnter);
                            tMax = std::min(tMax, slabExit);
                            isInside = tMin <= tMax;
                        }
                        if (!isInside) {
                            continue;
                        }
                        for (const float t : { tMin, tMax }) {
                            result.m_sum += FromBoxLocal(other, ClampToBoxLocal(other, middle + localHalfAxes[i] * t));
                            ++result.m_count;
                        }
                    }
                }
            }
            return result;
        }

        /// @brief point を、箱 a と箱 b の両方の中（表面を含む）に寄せる。
        /// @note  深く重なっていて、最も深い点どうしを結ぶ線が共通部分を通らないとき（一方が薄い箱を斜めに突き抜けているときなど）の接触点に使う。
        ///        まず 2 つの箱に交互に収めることを、差が十分に小さくなるまで繰り返す（共通部分の中にあれば、そのまま返す）。
        ///        決まった回数で小さくならないとき（薄い箱どうしが浅い角度で交わるときなど）は、共通部分の頂点（それぞれの辺をもう一方で
        ///        切り取った両端）の平均にする。平均は共通部分の中にある。
        [[nodiscard]] Vector3 PullIntoBoxes(const CollisionShape& a, const CollisionShape& b, const Vector3& point) {
            const float tolerance = kRelativeEpsilon * std::max(GetMaxHalfExtent(a), GetMaxHalfExtent(b));
            Vector3 result = point;
            for (int i = 0; i < kPullIterations; ++i) {
                const Vector3 inA = ClosestPointOnBox(a, result);
                result = ClosestPointOnBox(b, inA);
                if ((result - inA).LengthSquared() <= tolerance * tolerance) {
                    return result;
                }
            }
            const PointSum fromA = SumClippedEdgeEnds(a, b);
            const PointSum fromB = SumClippedEdgeEnds(b, a);
            const int count = fromA.m_count + fromB.m_count;
            if (count == 0) {
                return result;
            }
            const Vector3 average = (fromA.m_sum + fromB.m_sum) / static_cast<float>(count);
            return ClosestPointOnBox(b, ClosestPointOnBox(a, average));
        }

        /// @brief 箱 a と箱 b の接触（分離軸の判定。面の 6 軸と、辺と辺の外積の 9 軸）。
        [[nodiscard]] std::optional<CollisionContact> TryGetBoxBoxContact(const CollisionShape& a, const CollisionShape& b) {
            const Vector3 toA = a.m_center - b.m_center;
            const std::array<Vector3, 3> axesA = GetBoxAxes(a);
            const std::array<Vector3, 3> axesB = GetBoxAxes(b);
            const std::array<float, 3> halfExtentsA = GetBoxHalfExtents(a);
            const std::array<float, 3> halfExtentsB = GetBoxHalfExtents(b);
            const auto projectBox = [](const std::array<Vector3, 3>& axes, const std::array<float, 3>& halfExtents, const Vector3& axis) {
                return halfExtents[0] * std::fabs(axes[0].Dot(axis)) + halfExtents[1] * std::fabs(axes[1].Dot(axis)) +
                    halfExtents[2] * std::fabs(axes[2].Dot(axis));
            };
            SeparatingAxisSearch search;
            // 同じ平面に並ぶ平たい箱などで、面の軸と辺の軸の押し出しが丸めの誤差ほどしか違わないときは、面の軸を使う
            search.m_edgeTolerance = kRelativeEpsilon * std::max(GetMaxHalfExtent(a), GetMaxHalfExtent(b));
            const auto testAxis = [&](const Vector3& axis, int index, bool isEdgeAxis) {
                return search.AddAxisIfOverlapping(axis, toA.Dot(axis), projectBox(axesA, halfExtentsA, axis) + projectBox(axesB, halfExtentsB, axis), index,
                    isEdgeAxis);
            };
            // 軸の番号: 0 ～ 2 は a の面、3 ～ 5 は b の面、6 + 3i + j は a の軸 i と b の軸 j の外積
            for (int i = 0; i < 3; ++i) {
                if (!testAxis(axesA[static_cast<std::size_t>(i)], i, false)) {
                    return std::nullopt;
                }
            }
            for (int j = 0; j < 3; ++j) {
                if (!testAxis(axesB[static_cast<std::size_t>(j)], 3 + j, false)) {
                    return std::nullopt;
                }
            }
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    // 外積は double で求める（ほぼ平行な辺どうしでも、float の丸めで軸の向きがずれないように）
                    const Vector3& axisA = axesA[static_cast<std::size_t>(i)];
                    const Vector3& axisB = axesB[static_cast<std::size_t>(j)];
                    const double crossX = static_cast<double>(axisA.y) * axisB.z - static_cast<double>(axisA.z) * axisB.y;
                    const double crossY = static_cast<double>(axisA.z) * axisB.x - static_cast<double>(axisA.x) * axisB.z;
                    const double crossZ = static_cast<double>(axisA.x) * axisB.y - static_cast<double>(axisA.y) * axisB.x;
                    const double crossLengthSquared = crossX * crossX + crossY * crossY + crossZ * crossZ;
                    if (crossLengthSquared > static_cast<double>(kExactAxisSinSquaredEpsilon)) {
                        const double inverseLength = 1.0 / std::sqrt(crossLengthSquared);
                        const Vector3 axis(static_cast<float>(crossX * inverseLength), static_cast<float>(crossY * inverseLength),
                            static_cast<float>(crossZ * inverseLength));
                        if (!testAxis(axis, 6 + 3 * i + j, true)) {
                            return std::nullopt;
                        }
                    }
                }
            }

            CollisionContact contact;
            contact.m_normal = search.GetNormal();
            contact.m_penetration = search.m_bestOverlap;
            if (search.m_bestIndex >= 6) {
                // 辺と辺: それぞれの、選ばれた軸の向きの辺のうち相手に向かって最も出ている辺の、互いに最も近い点の真ん中
                // （深く重なっているときは、重なっている区間の真ん中へ寄せる）
                const std::size_t i = static_cast<std::size_t>((search.m_bestIndex - 6) / 3);
                const std::size_t j = static_cast<std::size_t>((search.m_bestIndex - 6) % 3);
                const Vector3 edgeCenterA = GetSupportEdgeCenter(a, i, -contact.m_normal, b.m_center);
                const Vector3 edgeCenterB = GetSupportEdgeCenter(b, j, contact.m_normal, a.m_center);
                const Vector3 halfEdgeA = axesA[i] * halfExtentsA[i];
                const Vector3 halfEdgeB = axesB[j] * halfExtentsB[j];
                const SegmentClosestPoints closest = GetClosestPointsOnSegments(edgeCenterA - halfEdgeA, edgeCenterA + halfEdgeA, edgeCenterB - halfEdgeB,
                    edgeCenterB + halfEdgeB);
                const float middle = GetOverlapMiddle(contact.m_penetration, GetBoxThickness(a, contact.m_normal), GetBoxThickness(b, contact.m_normal));
                contact.m_point = closest.m_onFirst + (closest.m_onSecond - closest.m_onFirst) * (middle / contact.m_penetration);
            }
            else if (search.m_bestIndex >= 3) {
                // b の面: 法線は b から a へ向くので、そのまま b の面の法線
                contact.m_point = GetFaceContactPoint(b, search.m_bestIndex - 3, contact.m_normal, a);
            }
            else {
                // a の面: a から b へ向く面の法線は、法線の逆
                contact.m_point = GetFaceContactPoint(a, search.m_bestIndex, -contact.m_normal, b);
            }
            // 深く重なっていると、上の点が共通部分の外に出ることがあるので、両方の箱の中に寄せる
            contact.m_point = PullIntoBoxes(a, b, contact.m_point);
            return contact;
        }

        /// @brief a と b の組み合わせに合った求め方で、接触を求める（めり込みが 0 のものも返すことがある）。
        [[nodiscard]] std::optional<CollisionContact> FindContact(const CollisionShape& a, const CollisionShape& b) {
            switch (a.m_type) {
            case CollisionShapeType::Sphere:
                switch (b.m_type) {
                case CollisionShapeType::Sphere:
                    return TryGetSphereSphereContact(a.m_center, a.m_center - b.m_center, a.m_radius, b.m_radius, Vector3::Up());
                case CollisionShapeType::Capsule:
                    return TryGetSphereCapsuleContact(a.m_center, a.m_radius, b);
                case CollisionShapeType::Box:
                    return TryGetSphereBoxContact(a.m_center, a.m_radius, b);
                }
                break;
            case CollisionShapeType::Capsule:
                switch (b.m_type) {
                case CollisionShapeType::Sphere:
                    return Flipped(FindContact(b, a));
                case CollisionShapeType::Capsule:
                    return TryGetCapsuleCapsuleContact(a, b);
                case CollisionShapeType::Box:
                    return TryGetCapsuleBoxContact(a, b);
                }
                break;
            case CollisionShapeType::Box:
                switch (b.m_type) {
                case CollisionShapeType::Sphere:
                case CollisionShapeType::Capsule:
                    return Flipped(FindContact(b, a));
                case CollisionShapeType::Box:
                    return TryGetBoxBoxContact(a, b);
                }
                break;
            }
            return std::nullopt;
        }
    } // namespace

    std::optional<CollisionContact> TryGetContact(const CollisionShape& a, const CollisionShape& b) {
        const std::optional<CollisionContact> contact = FindContact(a, b);
        // 接しているだけのときは、距離の平方根が丸めでちょうど半径の和になり、めり込みが 0 になることがあるので、重なっていないとする
        if (contact && !(contact->m_penetration > 0.0f)) {
            return std::nullopt;
        }
        return contact;
    }
} // namespace Engine
