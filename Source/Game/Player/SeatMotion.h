#pragma once

#include <algorithm>
#include <cmath>

#include "Engine/Utility/Math/Vector3.h"

/// @brief 椅子に座る・立つ時の目の動き（CPU の値。FirstPersonWalker が使い、TestsG01 で試す。計画 plan_camp_chairs.md）。
/// @note  座る時は、座る前の目の位置から座面の上へ、立つ時は、座面の上から立つ所の目の位置へ動かす。座る動きの途中は立てず、立つ動きの途中は座れないので、目は飛ばない。
class SeatMotion final {
public:
    /// @brief 座る・立つの動きの秒。
    static constexpr float kSeatMoveSeconds = 0.6f;
    static constexpr float kStandMoveSeconds = 0.4f;

    /// @brief 座り始める（座っている間と、立つ動きの途中は何もしない）。
    /// @param fromEye  座る前の目の位置
    /// @param fromYaw  座る前の左右の向き（ラジアン）
    /// @param seatEye  座った時の目の位置
    /// @param seatYaw  椅子の向き（ラジアン）
    /// @return 座り始めたら true
    bool Sit(const Engine::Vector3& fromEye, float fromYaw, const Engine::Vector3& seatEye, float seatYaw) {
        if (!CanSit()) {
            return false;
        }
        m_isSeated = true;
        m_fromEye = fromEye;
        m_fromYaw = fromYaw;
        m_seatEye = seatEye;
        m_seatYaw = seatYaw;
        return true;
    }

    /// @brief 立ち始める（座る動きが終わっている時だけ効く）。
    /// @return 立ち始めたら true
    bool Stand() {
        if (!IsSettled()) {
            return false;
        }
        m_isSeated = false;
        return true;
    }

    /// @brief 動きを進める。
    void Update(float deltaTime) {
        const float step = std::max(deltaTime, 0.0f) / (m_isSeated ? kSeatMoveSeconds : kStandMoveSeconds);
        m_blend = std::clamp(m_blend + (m_isSeated ? step : -step), 0.0f, 1.0f);
    }

    /// @brief 座っているか（座る動きの途中も含む。立つ動きの途中は含まない）。
    [[nodiscard]] bool IsSeated() const { return m_isSeated; }
    /// @brief 座る動きが終わって、座面の上にいるか（立てる）。
    [[nodiscard]] bool IsSettled() const { return m_isSeated && m_blend >= 1.0f; }
    /// @brief 座れるか（座っておらず、立つ動きも終わっている）。
    [[nodiscard]] bool CanSit() const { return !m_isSeated && m_blend <= 0.0f; }
    [[nodiscard]] float GetSeatYaw() const { return m_seatYaw; }

    /// @brief 座る動きの途中の左右の向き（座る前の向きから椅子の向きへ、近い方に回す）。
    [[nodiscard]] float ComputeSittingYaw() const { return m_fromYaw + std::remainder(m_seatYaw - m_fromYaw, 6.28318530718f) * ComputeEasedBlend(); }

    /// @brief 今の目の位置。
    /// @param standingEye 立つ所（座っていなければ、今いる所）の目の位置
    [[nodiscard]] Engine::Vector3 ComputeEye(const Engine::Vector3& standingEye) const {
        const Engine::Vector3& from = m_isSeated ? m_fromEye : standingEye;
        return from + (m_seatEye - from) * ComputeEasedBlend();
    }

private:
    [[nodiscard]] float ComputeEasedBlend() const { return m_blend * m_blend * (3.0f - 2.0f * m_blend); }

    bool m_isSeated = false;
    float m_blend = 0.0f;       ///< 座面の上への寄り具合（0 で座る前か立つ所、1 で座面の上）
    Engine::Vector3 m_fromEye;  ///< 座る前の目の位置
    float m_fromYaw = 0.0f;     ///< 座る前の向き
    Engine::Vector3 m_seatEye;  ///< 座った時の目の位置
    float m_seatYaw = 0.0f;     ///< 椅子の向き
};
