#include "Engine/Scene/Physics/ContactManifold.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include "Engine/Scene/Physics/CollisionContact.h"

namespace Engine {
    namespace {
        /// @brief 法線が箱の面の向きにそろっているとみなす値（面の軸と法線の内積の絶対値。約 8 度まで）。
        /// @note  箱どうしの面の軸で決まった法線は、面の軸そのもの（内積 1）になる。辺と辺の軸で決まった法線は、ふつうこれより傾く。
        constexpr float kFaceAlignment = 0.99f;

        /// @brief カプセルの 2 本の線分を平行とみなす値（向きの内積の絶対値。約 5.7 度まで）。
        constexpr float kParallelSegments = 0.995f;

        /// @brief 同じ点とみなす距離の、形の大きさに対する割合（切り取りで重なった点を 1 つにする）。
        constexpr float kSamePointRatio = 1.0e-4f;

        /// @brief 接点を減らすときに、最も深い点と同じ深さとみなす差（メートル）。
        constexpr float kSameDepth = 0.001f;

        /// @brief 箱の面 1 つ（基準の面）。
        struct BoxFace final {
            Vector3 m_center;  ///< 面の中心
            Vector3 m_normal;  ///< 外向きの法線（長さ 1）
            Vector3 m_axisU;   ///< 面の 1 つ目の向き（長さ 1）
            Vector3 m_axisV;   ///< 面の 2 つ目の向き（長さ 1）
            float m_halfU = 0; ///< 中心から m_axisU の向きの辺までの距離
            float m_halfV = 0; ///< 中心から m_axisV の向きの辺までの距離
        };

        [[nodiscard]] std::array<Vector3, 3> GetAxes(const CollisionShape& box) { return { box.m_axisX, box.m_axisY, box.m_axisZ }; }

        [[nodiscard]] std::array<float, 3> GetHalfExtents(const CollisionShape& box) {
            return { box.m_halfExtents.x, box.m_halfExtents.y, box.m_halfExtents.z };
        }

        /// @brief 箱の面のうち、外向きの法線が direction に最も向く面。
        /// @param alignment 選んだ面の法線と direction の内積（出力）
        [[nodiscard]] BoxFace GetMostAlignedFace(const CollisionShape& box, const Vector3& direction, float& alignment) {
            const std::array<Vector3, 3> axes = GetAxes(box);
            const std::array<float, 3> halfExtents = GetHalfExtents(box);
            std::size_t best = 0;
            float bestDot = 0.0f;
            for (std::size_t i = 0; i < 3; ++i) {
                const float dot = axes[i].Dot(direction);
                if (std::fabs(dot) > std::fabs(bestDot)) {
                    best = i;
                    bestDot = dot;
                }
            }
            const float sign = bestDot < 0.0f ? -1.0f : 1.0f;
            const std::size_t u = (best + 1) % 3;
            const std::size_t v = (best + 2) % 3;
            BoxFace face;
            face.m_normal = axes[best] * sign;
            face.m_center = box.m_center + face.m_normal * halfExtents[best];
            face.m_axisU = axes[u];
            face.m_axisV = axes[v];
            face.m_halfU = halfExtents[u];
            face.m_halfV = halfExtents[v];
            alignment = std::fabs(bestDot);
            return face;
        }

        /// @brief 面の 4 頂点（ぐるりと回る順）。
        [[nodiscard]] std::vector<Vector3> GetFaceVertices(const BoxFace& face) {
            const Vector3 u = face.m_axisU * face.m_halfU;
            const Vector3 v = face.m_axisV * face.m_halfV;
            return { face.m_center + u + v, face.m_center - u + v, face.m_center - u - v, face.m_center + u - v };
        }

        /// @brief 多角形 polygon を、平面（dot(点, normal) <= offset の側を残す）で切り取る（Sutherland–Hodgman）。
        /// @note  2 点の多角形（線分）も切り取れる（往復の 2 辺として扱うので、切り取った端が 2 回入ることがある。呼ぶ側で 1 つにする）。
        [[nodiscard]] std::vector<Vector3> ClipPolygon(const std::vector<Vector3>& polygon, const Vector3& normal, float offset) {
            std::vector<Vector3> result;
            const std::size_t count = polygon.size();
            for (std::size_t i = 0; i < count; ++i) {
                const Vector3& current = polygon[i];
                const Vector3& next = polygon[(i + 1) % count];
                const float currentDistance = current.Dot(normal) - offset;
                const float nextDistance = next.Dot(normal) - offset;
                if (currentDistance <= 0.0f) {
                    result.push_back(current);
                }
                if ((currentDistance < 0.0f && nextDistance > 0.0f) || (currentDistance > 0.0f && nextDistance < 0.0f)) {
                    const float t = currentDistance / (currentDistance - nextDistance);
                    result.push_back(current + (next - current) * t);
                }
            }
            return result;
        }

        /// @brief 点の組を、最も深い点と、囲む面積が大きくなる点を選んで、kMaxPoints 点以下にする。
        /// @note  最も深い点との深さの差が kSameDepth 以内の点が複数あれば、そのうち面の上の決まった向きに最も遠い点から選ぶ（面で接して
        ///        深さがほぼそろうと、深さのわずかな揺れで選ぶ点が固定ステップごとに変わり、温めた始めの衝撃が別の点に移って、ねじって積んだ
        ///        箱が横へずれるため）。
        /// @param normal 面積を測る面の法線
        void ReducePoints(std::vector<ContactManifoldPoint>& points, const Vector3& normal) {
            if (points.size() <= static_cast<std::size_t>(ContactManifold::kMaxPoints)) {
                return;
            }
            std::vector<ContactManifoldPoint> chosen;
            // 1. 最も深い点（深さがほぼ同じ点の中では、面の上の決まった向きに最も遠い点）
            float deepest = points[0].m_penetration;
            for (const ContactManifoldPoint& point : points) {
                deepest = std::max(deepest, point.m_penetration);
            }
            const Vector3 reference = std::fabs(normal.y) < 0.9f ? Vector3::Up() : Vector3::Right();
            const Vector3 direction = reference - normal * normal.Dot(reference);
            std::size_t first = points.size();
            for (std::size_t i = 0; i < points.size(); ++i) {
                if (points[i].m_penetration >= deepest - kSameDepth &&
                    (first == points.size() || points[i].m_position.Dot(direction) > points[first].m_position.Dot(direction))) {
                    first = i;
                }
            }
            chosen.push_back(points[first]);
            // 2. 1 から最も遠い点
            const Vector3 p0 = points[first].m_position;
            std::size_t second = first;
            float bestDistance = -1.0f;
            for (std::size_t i = 0; i < points.size(); ++i) {
                const float distance = (points[i].m_position - p0).LengthSquared();
                if (i != first && distance > bestDistance) {
                    bestDistance = distance;
                    second = i;
                }
            }
            chosen.push_back(points[second]);
            const Vector3 p1 = points[second].m_position;
            const auto signedArea = [&](const Vector3& p) { return (p1 - p0).Cross(p - p0).Dot(normal); };
            // 3. 1 と 2 の線から最も離れた点（片側）
            std::size_t third = first;
            float bestArea = 0.0f;
            for (std::size_t i = 0; i < points.size(); ++i) {
                const float area = std::fabs(signedArea(points[i].m_position));
                if (i != first && i != second && area > bestArea) {
                    bestArea = area;
                    third = i;
                }
            }
            if (third != first) {
                chosen.push_back(points[third]);
                // 4. 3 と反対の側で、最も離れた点
                const float side = signedArea(points[third].m_position) > 0.0f ? 1.0f : -1.0f;
                std::size_t fourth = first;
                float bestOpposite = 0.0f;
                for (std::size_t i = 0; i < points.size(); ++i) {
                    const float opposite = -side * signedArea(points[i].m_position);
                    if (i != first && i != second && i != third && opposite > bestOpposite) {
                        bestOpposite = opposite;
                        fourth = i;
                    }
                }
                if (fourth != first) {
                    chosen.push_back(points[fourth]);
                }
            }
            points = std::move(chosen);
        }

        /// @brief 形の大きさ（同じ点とみなす距離を決めるのに使う）。
        [[nodiscard]] float GetShapeSize(const CollisionShape& shape) {
            switch (shape.m_type) {
            case CollisionShapeType::Box:
                return std::max({ shape.m_halfExtents.x, shape.m_halfExtents.y, shape.m_halfExtents.z });
            case CollisionShapeType::Capsule:
                return (shape.m_segmentEnd - shape.m_segmentStart).Length() * 0.5f + shape.m_radius;
            case CollisionShapeType::Sphere:
                return shape.m_radius;
            }
            return shape.m_radius;
        }

        /// @brief 基準の面 face（箱 reference の面）に、相手の形 incident を切り取って接点を作る。
        /// @return 切り取りで残った接点（無ければ空）
        [[nodiscard]] std::vector<ContactManifoldPoint> ClipAgainstFace(const BoxFace& face, const CollisionShape& incident) {
            // 相手の点（その点で基準の面の側へ最も出ている点）
            std::vector<Vector3> polygon;
            if (incident.m_type == CollisionShapeType::Box) {
                float unused = 0.0f;
                const BoxFace incidentFace = GetMostAlignedFace(incident, -face.m_normal, unused);
                polygon = GetFaceVertices(incidentFace);
            }
            else if (incident.m_type == CollisionShapeType::Capsule) {
                const Vector3 toSurface = -face.m_normal * incident.m_radius;
                polygon = { incident.m_segmentStart + toSurface, incident.m_segmentEnd + toSurface };
            }
            else {
                return {};
            }
            // 面の 4 辺で切り取る
            const std::array<Vector3, 2> sideAxes = { face.m_axisU, face.m_axisV };
            const std::array<float, 2> halves = { face.m_halfU, face.m_halfV };
            for (std::size_t i = 0; i < 2 && !polygon.empty(); ++i) {
                const float centerDot = face.m_center.Dot(sideAxes[i]);
                polygon = ClipPolygon(polygon, sideAxes[i], centerDot + halves[i]);
                if (!polygon.empty()) {
                    polygon = ClipPolygon(polygon, -sideAxes[i], -centerDot + halves[i]);
                }
            }
            // 面より内側の点を接点にする（面と相手の点の真ん中に置く）
            const float sameDistance = kSamePointRatio * std::max(GetShapeSize(incident), std::max(face.m_halfU, face.m_halfV));
            const float planeOffset = face.m_center.Dot(face.m_normal);
            std::vector<ContactManifoldPoint> points;
            for (const Vector3& vertex : polygon) {
                const float depth = planeOffset - vertex.Dot(face.m_normal);
                if (!(depth > 0.0f) || !std::isfinite(depth)) {
                    continue;
                }
                ContactManifoldPoint point;
                point.m_position = vertex + face.m_normal * (depth * 0.5f);
                point.m_penetration = depth;
                const bool isDuplicate = std::any_of(points.begin(), points.end(), [&](const ContactManifoldPoint& other) {
                    return (other.m_position - point.m_position).LengthSquared() <= sameDistance * sameDistance;
                });
                if (!isDuplicate) {
                    points.push_back(point);
                }
            }
            ReducePoints(points, face.m_normal);
            return points;
        }

        /// @brief ほぼ平行に並ぶカプセルどうしの、重なった区間の両端の 2 点（作れなければ空）。
        [[nodiscard]] std::vector<ContactManifoldPoint> GetParallelCapsulePoints(const CollisionShape& a, const CollisionShape& b, const Vector3& normal) {
            const Vector3 segmentA = a.m_segmentEnd - a.m_segmentStart;
            const Vector3 segmentB = b.m_segmentEnd - b.m_segmentStart;
            const float lengthA = segmentA.Length();
            const float lengthB = segmentB.Length();
            const float minLength = kSamePointRatio * std::max(GetShapeSize(a), GetShapeSize(b));
            if (!(lengthA > minLength) || !(lengthB > minLength)) {
                return {};
            }
            const Vector3 directionA = segmentA / lengthA;
            const Vector3 directionB = segmentB / lengthB;
            if (std::fabs(directionA.Dot(directionB)) < kParallelSegments) {
                return {};
            }
            // b の両端を a の直線に写した区間と、a の区間 [0, lengthA] の重なり
            const float t0 = (b.m_segmentStart - a.m_segmentStart).Dot(directionA);
            const float t1 = (b.m_segmentEnd - a.m_segmentStart).Dot(directionA);
            const float from = std::max(0.0f, std::min(t0, t1));
            const float to = std::min(lengthA, std::max(t0, t1));
            if (!(to - from > minLength)) {
                return {};
            }
            std::vector<ContactManifoldPoint> points;
            for (const float t : { from, to }) {
                const Vector3 onA = a.m_segmentStart + directionA * t;
                const float s = std::clamp((onA - b.m_segmentStart).Dot(directionB), 0.0f, lengthB);
                const Vector3 onB = b.m_segmentStart + directionB * s;
                const float distance = (onA - onB).Dot(normal);
                const float depth = a.m_radius + b.m_radius - distance;
                if (!(depth > 0.0f) || !std::isfinite(depth)) {
                    continue;
                }
                const Vector3 surfaceA = onA - normal * a.m_radius;
                const Vector3 surfaceB = onB + normal * b.m_radius;
                ContactManifoldPoint point;
                point.m_position = (surfaceA + surfaceB) * 0.5f;
                point.m_penetration = depth;
                points.push_back(point);
            }
            return points.size() == 2 ? points : std::vector<ContactManifoldPoint>{};
        }

        /// @brief 箱が絡む組の切り取り（法線が面にそろわないときは空）。
        [[nodiscard]] std::vector<ContactManifoldPoint> GetBoxClippedPoints(const CollisionShape& a, const CollisionShape& b, const Vector3& normal) {
            // 基準の面: b の箱なら +normal を向く面、a の箱なら -normal を向く面。そろい方が良いほう（同じなら b）を使う
            float alignmentA = -1.0f;
            float alignmentB = -1.0f;
            BoxFace faceA;
            BoxFace faceB;
            if (a.m_type == CollisionShapeType::Box) {
                faceA = GetMostAlignedFace(a, -normal, alignmentA);
                // 内積の向きも見る（-normal と逆を向く面は、基準にしない）
                if (faceA.m_normal.Dot(-normal) <= 0.0f) {
                    alignmentA = -1.0f;
                }
            }
            if (b.m_type == CollisionShapeType::Box) {
                faceB = GetMostAlignedFace(b, normal, alignmentB);
                if (faceB.m_normal.Dot(normal) <= 0.0f) {
                    alignmentB = -1.0f;
                }
            }
            if (alignmentB >= alignmentA && alignmentB >= kFaceAlignment) {
                return ClipAgainstFace(faceB, a);
            }
            if (alignmentA >= kFaceAlignment) {
                return ClipAgainstFace(faceA, b);
            }
            return {};
        }
    } // namespace

    std::optional<ContactManifold> TryGetContactManifold(const CollisionShape& a, const CollisionShape& b) {
        const std::optional<CollisionContact> contact = TryGetContact(a, b);
        if (!contact) {
            return std::nullopt;
        }
        ContactManifold manifold;
        manifold.m_normal = contact->m_normal;
        manifold.m_contact = *contact;
        std::vector<ContactManifoldPoint> points;
        if (a.m_type == CollisionShapeType::Box || b.m_type == CollisionShapeType::Box) {
            points = GetBoxClippedPoints(a, b, contact->m_normal);
        }
        else if (a.m_type == CollisionShapeType::Capsule && b.m_type == CollisionShapeType::Capsule) {
            points = GetParallelCapsulePoints(a, b, contact->m_normal);
        }
        if (points.empty()) {
            manifold.m_points[0].m_position = contact->m_point;
            manifold.m_points[0].m_penetration = contact->m_penetration;
            manifold.m_pointCount = 1;
            return manifold;
        }
        manifold.m_pointCount = static_cast<int>(points.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            manifold.m_points[i] = points[i];
        }
        return manifold;
    }
} // namespace Engine
