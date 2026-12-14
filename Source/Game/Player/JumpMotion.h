#pragma once

#include <algorithm>

/// @brief 跳びと落ち（足の高さをワールドの高さで持つ CPU の値。FirstPersonWalker が使う。手の確かめの指摘 3 と、跳んで岩や倒木に乗る J3）。
/// @note  跳んでいる間も、水平の動きは歩きの決まり（ValleyWalkRules）のまま。足元の高さ（地形か、足の下の乗れる物の上）に着いたら着地する。
///        岩の上から歩いて外へ出た時は、StartFall で落ち始める（速さ 0 から重力で落ちる）。
class JumpMotion final {
public:
    /// @brief 跳び上がる速さ（m/秒。高さ約 0.45 m、平らな所なら空にいる間約 0.6 秒）。
    static constexpr float kJumpSpeed = 3.0f;
    /// @brief 重力の加速度（m/秒²）。
    static constexpr float kGravity = 9.8f;
    /// @brief 1 回の更新に使う時間の上限（秒。止まった後の大きな deltaTime で足元を突き抜けない）。
    static constexpr float kMaxStepSeconds = 0.05f;

    /// @brief 足の高さ footHeight から跳ぶ（地面にいる時だけ効く）。
    /// @return 跳んだら true
    bool Start(float footHeight) {
        if (m_isAirborne) {
            return false;
        }
        m_isAirborne = true;
        m_speed = kJumpSpeed;
        m_foot = footHeight;
        return true;
    }

    /// @brief 足の高さ footHeight から落ち始める（岩の上から歩いて外へ出た時。空にいる間は何もしない）。
    void StartFall(float footHeight) {
        if (m_isAirborne) {
            return;
        }
        m_isAirborne = true;
        m_speed = 0.0f;
        m_foot = footHeight;
    }

    /// @brief 進める。
    /// @param support 今の位置の足元の高さ（ワールド）
    /// @return この更新で着地したら true
    bool Update(float deltaTime, float support) {
        if (!m_isAirborne) {
            return false;
        }
        float remaining = std::max(deltaTime, 0.0f);
        while (remaining > 0.0f) {
            const float step = std::min(remaining, kMaxStepSeconds);
            remaining -= step;
            m_foot += m_speed * step - 0.5f * kGravity * step * step;
            m_speed -= kGravity * step;
            if (m_speed <= 0.0f && m_foot <= support) {
                m_foot = support;
                Cancel();
                return true;
            }
        }
        return false;
    }

    /// @brief 跳び・落ちをやめる（座る、椅子に座る、場所を替える時）。
    void Cancel() {
        m_isAirborne = false;
        m_speed = 0.0f;
    }

    [[nodiscard]] bool IsAirborne() const { return m_isAirborne; }
    /// @brief 空にいる間の足の高さ（ワールド。m）。地面にいる間は、最後に着いた高さ。
    [[nodiscard]] float GetFootHeight() const { return m_foot; }

private:
    bool m_isAirborne = false;
    float m_speed = 0.0f;
    float m_foot = 0.0f;
};
