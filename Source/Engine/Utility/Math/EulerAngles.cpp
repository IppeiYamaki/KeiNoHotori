#include "Engine/Utility/Math/EulerAngles.h"

#include <cmath>

#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Matrix.h"

namespace Engine {
    namespace {
        constexpr float kTwoPi = Math::kPi * 2.0f;
        constexpr float kMaxReferenceRadians = kTwoPi * 100.0f; ///< これより大きな近づける先は使わない（100 周。float の桁が 0.01 度より粗くなる前に戻す）

        /// @brief value に 2π の倍数を足して、reference に最も近くする。
        [[nodiscard]] float WrapNear(float value, float reference) { return value + kTwoPi * std::round((reference - value) / kTwoPi); }

        [[nodiscard]] Vector3 WrapNear(const Vector3& value, const Vector3& reference) {
            return { WrapNear(value.x, reference.x), WrapNear(value.y, reference.y), WrapNear(value.z, reference.z) };
        }

        /// @brief 各成分の差の絶対値の和。
        [[nodiscard]] float GetDistance(const Vector3& a, const Vector3& b) { return std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z); }

        /// @brief 2 つの回転がどれだけ近いか（四元数の内積の絶対値。1 なら同じ回転）。
        [[nodiscard]] float GetSimilarity(const Quaternion& a, const Quaternion& b) { return std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w); }
    } // namespace

    Vector3 ToEulerNearest(const Quaternion& rotation, const Vector3& reference) {
        const Quaternion normalized = rotation.Normalized();
        const Vector3 principal = normalized.ToEuler();
        const bool isReferenceUsable = IsFinite(reference) && std::fabs(reference.x) <= kMaxReferenceRadians && std::fabs(reference.y) <= kMaxReferenceRadians &&
            std::fabs(reference.z) <= kMaxReferenceRadians;
        if (!isReferenceUsable || !IsFinite(principal)) {
            return principal;
        }

        // ジンバルロック（ToEuler と同じ判定）: roll と yaw が同じ向きの周りの回転になり、足し引きだけが決まる。
        // reference の roll を保ち、yaw を合わせる（足すか引くかは、FromEuler に戻して同じ回転になる方を選ぶ）
        const float m32 = Matrix::Rotation(normalized).Get(2, 1);
        if (std::fabs(m32) > 1.0f - Math::kEpsilon) {
            const float roll = reference.z;
            const float yawPlus = principal.y + roll;
            const float yawMinus = principal.y - roll;
            const float similarityPlus = GetSimilarity(Quaternion::FromEuler(principal.x, yawPlus, roll), normalized);
            const float similarityMinus = GetSimilarity(Quaternion::FromEuler(principal.x, yawMinus, roll), normalized);
            const float yaw = similarityPlus >= similarityMinus ? yawPlus : yawMinus;
            return { WrapNear(principal.x, reference.x), WrapNear(yaw, reference.y), roll };
        }

        // 2 つの解（Z → X → Y の順のオイラー角は、(p, y, r) と (π − p, y + π, r + π) が同じ回転）を、それぞれ reference に寄せて、近い方を選ぶ
        const Vector3 first = WrapNear(principal, reference);
        const Vector3 second = WrapNear(Vector3(Math::kPi - principal.x, principal.y + Math::kPi, principal.z + Math::kPi), reference);
        return GetDistance(second, reference) < GetDistance(first, reference) ? second : first;
    }
} // namespace Engine
