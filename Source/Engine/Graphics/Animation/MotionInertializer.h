#pragma once

#include <optional>

#include "Engine/Graphics/Animation/ModelPose.h"

namespace Engine {
    // このヘッダーは、モーションの遷移の慣性化（Animator::InertializeMotion。Backlog 21）の計算を置く。D3D12 にも Scene にも触れない純粋な計算で、
    // どのスレッドから呼んでもよい。値の型（InertialCurve、InertialBoneOffset）と、それを作る関数と読む関数をまとめた（型だけを分けると、
    // 関数のヘッダーが型のヘッダーを include するだけになるため。CPP-HDR-005 の SHOULD から外れる理由）。

    /// @brief 1 つの値（角度か長さ。0 以上）を、決めた秒数で 0 へ減らす 5 次の多項式（MakeInertialCurve が作る）。
    /// @note  始めの値・速さ・加速度から、秒数の終わりで値と速さと加速度がちょうど 0 になる。始めの速さが値を広げる向き（正）なら 0 にして、
    ///        行き過ぎない。速さが大きく、秒数より早く 0 に着く物は、着く時刻（m_duration）を縮める。
    struct InertialCurve final {
        float m_x0 = 0.0f;       ///< 始めの値
        float m_v0 = 0.0f;       ///< 始めの速さ（1 秒あたり。0 以下）
        float m_a0 = 0.0f;       ///< 始めの加速度（0 以上）
        float m_a = 0.0f;        ///< t⁵ の係数
        float m_b = 0.0f;        ///< t⁴ の係数
        float m_c = 0.0f;        ///< t³ の係数
        float m_duration = 0.0f; ///< 0 に着く秒数（0 なら、いつも 0）
    };

    /// @brief 骨 1 本の、遷移の始めの差（回転は軸と角度、移動は向きと長さ）と、それを減らす曲線。
    struct InertialBoneOffset final {
        Vector3 m_rotationAxis;         ///< 差の回転の軸（長さ 1。差が無ければ 0）
        InertialCurve m_rotation;       ///< 差の回転の角度（ラジアン。0〜π）
        Vector3 m_translationDirection; ///< 差の移動の向き（長さ 1。差が無いか、移動を置かない骨なら 0）
        InertialCurve m_translation;    ///< 差の移動の長さ（m）
    };

    /// @brief 前のフレームの姿勢から速さを作るときの、前のフレームの秒数の上限（これより長いフレームの後は、速さを 0 にする。推測の値）。
    inline constexpr float kInertialMaxVelocityDeltaSeconds = 0.25f;

    /// @brief 値 x0 を、始めの速さ v0 で、duration 秒で 0 へ減らす曲線を作る。
    /// @param x0       始めの値（0 以上の有限の値。0 なら、いつも 0 の曲線）
    /// @param v0       始めの速さ（1 秒あたり。有限でない値は 0。正の値は 0 にする）
    /// @param duration 秒数（0 より大きい有限の値。それ以外は、いつも 0 の曲線）
    [[nodiscard]] InertialCurve MakeInertialCurve(float x0, float v0, float duration);

    /// @brief 曲線の elapsed 秒の値（0 未満の経過は 0 秒、着く時刻より後は 0。有限でない経過は 0）。
    [[nodiscard]] float EvaluateInertialCurve(const InertialCurve& curve, float elapsed);

    /// @brief 遷移の始めの、骨 1 本の差を作る（回転は「元 × 次の逆」の回転の軸と角度、移動は「元 − 次」の向きと長さ）。
    /// @param source            遷移の始めの今の姿勢（前のフレームに置いた値）
    /// @param previous          その前のフレームの姿勢（無ければ std::nullopt。速さは 0）
    /// @param previousDeltaTime previous から source までの秒数（0 以下・有限でない・kInertialMaxVelocityDeltaSeconds より長いなら、速さは 0）
    /// @param target            次のモーションの、遷移の始めの値（キーの無い骨は休みの値）
    /// @param duration          減らす秒数（0 より大きい有限の値）
    /// @param hasTranslation    移動を置く骨か（ModelBone::m_isTranslatable。false なら移動の差は作らない）
    [[nodiscard]] InertialBoneOffset MakeInertialBoneOffset(const BoneLocalPose& source, const std::optional<BoneLocalPose>& previous, float previousDeltaTime,
        const BoneLocalPose& target, float duration, bool hasTranslation);

    /// @brief 差を elapsed 秒の分だけ減らして、次のモーションの値 target に足した姿勢（回転は「差 × target」、移動は「差 + target」）。
    [[nodiscard]] BoneLocalPose ApplyInertialBoneOffset(const InertialBoneOffset& offset, const BoneLocalPose& target, float elapsed);
} // namespace Engine
