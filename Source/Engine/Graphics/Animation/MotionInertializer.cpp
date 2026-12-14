#include "Engine/Graphics/Animation/MotionInertializer.h"

#include <algorithm>
#include <cmath>

namespace Engine {
    namespace {
        /// @brief 差の回転と見なさない、軸の成分の長さの下限（角度でおよそ 2e-7 ラジアン）。
        constexpr float kMinAxisLength = 1.0e-7f;
        /// @brief 差の移動と見なさない長さの下限（m）。
        constexpr float kMinTranslationLength = 1.0e-7f;

        /// @brief 回転 q を、w が 0 以上の向き（短い方を回る）にそろえる。
        [[nodiscard]] Quaternion ToShortArc(const Quaternion& q) { return q.w < 0.0f ? Quaternion{ -q.x, -q.y, -q.z, -q.w } : q; }
    } // namespace

    InertialCurve MakeInertialCurve(float x0, float v0, float duration) {
        InertialCurve curve;
        if (!(x0 > 0.0f) || !std::isfinite(x0) || !(duration > 0.0f) || !std::isfinite(duration)) {
            return curve;
        }
        // 値を広げる向きの速さは 0 にする（行き過ぎない）。有限でない速さも 0
        const float speed = std::isfinite(v0) ? std::min(v0, 0.0f) : 0.0f;
        // 速さが大きければ、0 に着く時刻を縮める（そのままの秒数では、途中で 0 を越える）
        float t1 = duration;
        if (speed < 0.0f) {
            t1 = std::min(t1, -5.0f * x0 / speed);
        }
        // 始めの加速度（0 以上）と、終わりで値・速さ・加速度が 0 になる係数
        const float a0 = std::max(0.0f, (-8.0f * speed * t1 - 20.0f * x0) / (t1 * t1));
        const float t1Squared = t1 * t1;
        const float t1Cubed = t1Squared * t1;
        curve.m_x0 = x0;
        curve.m_v0 = speed;
        curve.m_a0 = a0;
        curve.m_a = -(a0 * t1Squared + 6.0f * speed * t1 + 12.0f * x0) / (2.0f * t1Cubed * t1Squared);
        curve.m_b = (3.0f * a0 * t1Squared + 16.0f * speed * t1 + 30.0f * x0) / (2.0f * t1Squared * t1Squared);
        curve.m_c = -(3.0f * a0 * t1Squared + 12.0f * speed * t1 + 20.0f * x0) / (2.0f * t1Cubed);
        curve.m_duration = t1;
        return curve;
    }

    float EvaluateInertialCurve(const InertialCurve& curve, float elapsed) {
        const float t = std::isfinite(elapsed) ? std::max(elapsed, 0.0f) : curve.m_duration;
        if (t >= curve.m_duration) {
            return 0.0f;
        }
        // 丸めで 0 を少し下回る所は 0 にする（角度と長さは 0 以上）
        const float value = ((((curve.m_a * t + curve.m_b) * t + curve.m_c) * t + 0.5f * curve.m_a0) * t + curve.m_v0) * t + curve.m_x0;
        return std::max(value, 0.0f);
    }

    InertialBoneOffset MakeInertialBoneOffset(const BoneLocalPose& source, const std::optional<BoneLocalPose>& previous, float previousDeltaTime,
        const BoneLocalPose& target, float duration, bool hasTranslation) {
        InertialBoneOffset offset;
        const bool hasVelocity = previous.has_value() && previousDeltaTime > 0.0f && previousDeltaTime <= kInertialMaxVelocityDeltaSeconds;
        const Quaternion targetInverse = target.m_rotation.Normalized().Inverse();

        // 回転: 差 = 元 × 次の逆（「差の後に次」で元に戻る）。軸と角度にし、前のフレームの差を同じ軸に写して速さを作る
        const Quaternion difference = ToShortArc((source.m_rotation.Normalized() * targetInverse).Normalized());
        const Vector3 axis(difference.x, difference.y, difference.z);
        const float axisLength = axis.Length();
        if (axisLength > kMinAxisLength) {
            offset.m_rotationAxis = axis / axisLength;
            const float angle = 2.0f * std::atan2(axisLength, difference.w);
            float speed = 0.0f;
            if (hasVelocity) {
                Quaternion previousDifference = (previous->m_rotation.Normalized() * targetInverse).Normalized();
                // 今の差と同じ側にそろえてから、軸に写した角度を取る（軸の向きの成分だけを見る）
                if (previousDifference.x * difference.x + previousDifference.y * difference.y + previousDifference.z * difference.z +
                        previousDifference.w * difference.w <
                    0.0f) {
                    previousDifference = Quaternion{ -previousDifference.x, -previousDifference.y, -previousDifference.z, -previousDifference.w };
                }
                const float projected = previousDifference.x * offset.m_rotationAxis.x + previousDifference.y * offset.m_rotationAxis.y +
                    previousDifference.z * offset.m_rotationAxis.z;
                const float previousAngle = 2.0f * std::atan2(projected, previousDifference.w);
                speed = (angle - previousAngle) / previousDeltaTime;
            }
            offset.m_rotation = MakeInertialCurve(angle, speed, duration);
        }

        // 移動: 差 = 元 − 次。向きと長さにし、前のフレームの差を同じ向きに写して速さを作る
        if (hasTranslation) {
            const Vector3 translation = source.m_translation - target.m_translation;
            const float length = translation.Length();
            if (length > kMinTranslationLength && std::isfinite(length)) {
                offset.m_translationDirection = translation / length;
                float speed = 0.0f;
                if (hasVelocity) {
                    const Vector3 previousTranslation = previous->m_translation - target.m_translation;
                    const float previousLength = previousTranslation.x * offset.m_translationDirection.x + previousTranslation.y * offset.m_translationDirection.y +
                        previousTranslation.z * offset.m_translationDirection.z;
                    speed = (length - previousLength) / previousDeltaTime;
                }
                offset.m_translation = MakeInertialCurve(length, speed, duration);
            }
        }
        return offset;
    }

    BoneLocalPose ApplyInertialBoneOffset(const InertialBoneOffset& offset, const BoneLocalPose& target, float elapsed) {
        BoneLocalPose pose = target;
        const float angle = EvaluateInertialCurve(offset.m_rotation, elapsed);
        if (angle > 0.0f) {
            pose.m_rotation = (Quaternion::FromAxisAngle(offset.m_rotationAxis, angle) * target.m_rotation).Normalized();
        }
        const float length = EvaluateInertialCurve(offset.m_translation, elapsed);
        if (length > 0.0f) {
            pose.m_translation = target.m_translation + offset.m_translationDirection * length;
        }
        return pose;
    }
} // namespace Engine
