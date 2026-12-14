#include "Engine/Utility/Math/Ray.h"

#include <algorithm>
#include <cmath>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief 向きとして使える値か（有限で、長さが Math::kEpsilon より大きい。Vector3::Normalized が 0 を返す閾値と同じ）。
        [[nodiscard]] bool IsUsableDirection(const Vector3& direction) { return IsFinite(direction) && direction.LengthSquared() > Math::kEpsilon * Math::kEpsilon; }

        /// @brief 向きを長さ 1 にする。長さの 2 乗が float の範囲を超える大きな向き（成分が約 1.8e19 より大きい）は、一番大きい成分で割ってから
        ///        長さ 1 にする（そのまま Normalized すると、長さが +inf になって 0 のベクトルになる）。
        [[nodiscard]] Vector3 ToUnitDirection(const Vector3& direction) {
            if (std::isfinite(direction.LengthSquared())) {
                return direction.Normalized();
            }
            const float largest = std::max({ std::fabs(direction.x), std::fabs(direction.y), std::fabs(direction.z) });
            return (direction / largest).Normalized();
        }
    } // namespace

    Ray::Ray(const Vector3& origin, const Vector3& direction) : m_origin(origin) {
        const bool isValid = IsFinite(origin) && IsUsableDirection(direction);
        ENGINE_ASSERT(isValid, "Ray origin must be finite and direction must be a finite non-zero vector.");
        m_direction = isValid ? ToUnitDirection(direction) : Vector3::Zero();
    }

    std::optional<Ray> Ray::TryFromScreenPoint(const Vector2& screenPoint, const Vector2& screenSize, const Matrix& view, const Matrix& projection) {
        if (!std::isfinite(screenPoint.x) || !std::isfinite(screenPoint.y) || !(screenSize.x > 0.0f) || !(screenSize.y > 0.0f) || !std::isfinite(screenSize.x) ||
            !std::isfinite(screenSize.y)) {
            return std::nullopt;
        }
        // 画面の点を NDC にする（D3D のビューポートの変換の逆。D3D11 と D3D12 で同じ。左上が (-1, 1)、右下が (1, -1)）
        const float ndcX = 2.0f * screenPoint.x / screenSize.x - 1.0f;
        const float ndcY = 1.0f - 2.0f * screenPoint.y / screenSize.y;

        // 射影の逆とビューの逆は別々に求める（view * projection をまとめて逆にすると、遠い面ほど float の桁が落ちる。ShadowCascadeFitting と同じ）
        bool isInvertible = false;
        const Matrix inverseProjection = projection.Inverse(&isInvertible);
        if (!isInvertible) {
            return std::nullopt;
        }
        const Matrix inverseView = view.Inverse(&isInvertible);
        if (!isInvertible) {
            return std::nullopt;
        }

        // 近い面（深度 0）と遠い面（深度 1）の点をビューの空間に戻し（TransformPoint は w で割る）、ワールドへ移す
        const Vector3 nearInView = inverseProjection.TransformPoint(Vector3(ndcX, ndcY, 0.0f));
        const Vector3 farInView = inverseProjection.TransformPoint(Vector3(ndcX, ndcY, 1.0f));
        const Vector3 origin = inverseView.TransformPoint(nearInView);
        const Vector3 direction = inverseView.TransformDirection(farInView - nearInView);
        if (!IsFinite(origin) || !IsUsableDirection(direction)) {
            return std::nullopt;
        }
        return Ray(origin, direction);
    }

    std::optional<float> Ray::TryIntersectPlane(const Vector3& planePoint, const Vector3& planeNormal) const {
        if (!IsValid() || !IsFinite(planePoint) || !IsFinite(planeNormal)) {
            return std::nullopt;
        }
        const float normalLength = planeNormal.Length();
        if (!(normalLength > Math::kEpsilon)) {
            return std::nullopt;
        }
        // (o + t d - p) · n = 0 から t = ((p - o) · n) / (d · n)
        const float denominator = m_direction.Dot(planeNormal);
        if (!(std::fabs(denominator) > Math::kEpsilon * normalLength)) {
            return std::nullopt; // 平行（交わりが無いか、平面の上を進む）
        }
        const float distance = (planePoint - m_origin).Dot(planeNormal) / denominator;
        if (!std::isfinite(distance) || distance < 0.0f) {
            return std::nullopt; // 後ろ
        }
        return distance == 0.0f ? 0.0f : distance; // -0 を +0 にする
    }

    std::optional<float> Ray::TryGetClosestLineParameter(const Vector3& linePoint, const Vector3& lineDirection) const {
        if (!IsValid() || !IsFinite(linePoint) || !IsUsableDirection(lineDirection)) {
            return std::nullopt;
        }
        // レイ o + t d と直線 a + s u（どちらも長さ 1）の最も近い点。w0 = o - a、b = d · u、e = u · w0、f = d · w0 として、
        // t = (b e - f) / (1 - b²)、s = (e - b f) / (1 - b²)。1 - b² は |d × u|² で求める（b が 1 に近いと 1 - b² は桁が落ちる）
        const Vector3 lineUnit = ToUnitDirection(lineDirection);
        const float denominator = m_direction.Cross(lineUnit).LengthSquared();
        if (!(denominator > Math::kEpsilon)) {
            return std::nullopt; // ほぼ平行
        }
        const Vector3 toOrigin = m_origin - linePoint;
        const float b = m_direction.Dot(lineUnit);
        const float e = lineUnit.Dot(toOrigin);
        const float f = m_direction.Dot(toOrigin);
        const float rayDistance = (b * e - f) / denominator;
        const float lineParameter = (e - b * f) / denominator;
        if (!std::isfinite(rayDistance) || !std::isfinite(lineParameter) || rayDistance < 0.0f) {
            return std::nullopt; // 最も近い点がレイの始点より後ろ
        }
        return lineParameter;
    }

    bool Ray::IsValid() const { return IsFinite(m_origin) && m_direction.LengthSquared() > 0.0f; }
} // namespace Engine
