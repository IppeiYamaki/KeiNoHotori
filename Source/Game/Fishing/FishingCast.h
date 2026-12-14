#pragma once

#include "Game/River/RiverFlowField.h"

/// @brief 投げる・待つの段階。
enum class FishingPhase {
    Idle,     ///< 竿を構えていない
    Charging, ///< 溜めている
    Flying,   ///< 浮きが飛んでいる
    Drifting, ///< 浮きが水に乗っている
};

/// @brief 投げて浮きを流す決まり（D3D12 にも Scene にも触れない CPU の値。F2 の段 d）。
/// @note  溜めの長さで 3〜15 m 投げ、水に落ちた浮きは焼いた流れに乗る。水が浅い所と、糸の届かない所では止まる。水の外に落ちたら Idle に戻る。
///        浮きが流れている間に、立つ所が歩いて糸の届く長さより離れたら、自動で Idle に戻る（段 e の e8）。
class FishingCast final {
public:
    static constexpr float kMinCastDistance = 3.0f;   ///< 一番短い投げ（m）
    static constexpr float kMaxCastDistance = 15.0f;  ///< 一番長い投げ（m）
    static constexpr float kChargeSeconds = 1.5f;     ///< 一番長い投げまで溜める時間（秒）
    static constexpr float kMaxLineLength = 18.0f;    ///< 糸の届く長さ（m。立つ所からの水平の距離）
    static constexpr float kLineSlack = 0.05f;        ///< 歩いて離れたとき、糸を上げるまでの余り（m。e8）
    static constexpr float kFloatBaseSpeed = 0.06f;   ///< ふだんの川の浮きの速さ（m/s。流れがこれより遅ければ流れのまま）
    static constexpr float kFloatFastExtra = 0.24f;   ///< 流れが速い所で足す速さ（m/s。一番速い所で約 0.3 m/s）
    static constexpr float kFastFlowStart = 0.8f;     ///< 浮きが速くなり始める流れの速さ（m/s）
    static constexpr float kFastFlowFull = 2.4f;      ///< 足す速さが全部になる流れの速さ（m/s）
    static constexpr float kFlowFollowRate = 1.5f;    ///< 浮きの速さが流れに追いつく速さ（1/秒）
    static constexpr float kMinFloatDepth = 0.05f;    ///< 浮きが進める一番浅い水深（m）
    static constexpr float kFlightBaseSeconds = 0.35f; ///< 飛ぶ時間の基本（秒）
    static constexpr float kFlightSecondsPerMeter = 0.05f; ///< 飛ぶ時間の、1 m あたりの増え（秒）
    static constexpr float kArcHeightPerMeter = 0.18f; ///< 飛ぶ弧の高さの、1 m あたりの増え（m）
    static constexpr float kMaxStepSeconds = 0.1f;    ///< 1 回の更新に使う時間の上限（秒）

    /// @brief 流れの速さから、浮きの速さを決める（焼いた流れは本物の水の速さで、眺めて待つには速い。ふだんはとても遅く、流れが速い所だけ少し速くする）。
    /// @param flowSpeed 流れの速さ（m/s。0 以上）
    /// @return 浮きの速さ（m/s）
    [[nodiscard]] static float ComputeFloatSpeed(float flowSpeed);

    [[nodiscard]] FishingPhase GetPhase() const { return m_phase; }
    /// @brief 溜めの量（0〜1。Charging の間だけ増える）。
    [[nodiscard]] float GetCharge() const { return m_charge; }
    [[nodiscard]] float GetFloatX() const { return m_x; }
    [[nodiscard]] float GetFloatY() const { return m_y; }
    [[nodiscard]] float GetFloatZ() const { return m_z; }
    /// @brief 浮きが見えているか（飛んでいるか、水に乗っている）。
    [[nodiscard]] bool HasFloat() const { return m_phase == FishingPhase::Flying || m_phase == FishingPhase::Drifting; }

    /// @brief 浮きの速さの倍率（段 f のつまみ。ComputeFloatSpeed に掛ける。0〜5 に収め、有限でなければ 1）。
    void SetFloatSpeedScale(float scale);
    [[nodiscard]] float GetFloatSpeedScale() const { return m_floatSpeedScale; }

    /// @brief 溜め始める（Idle のときだけ）。
    void BeginCharge();
    /// @brief 溜めをやめる（投げない）。
    void CancelCharge();
    /// @brief 溜めた量で投げる（Charging のときだけ）。
    /// @param field 流れ（落ちる所の水面を読む）
    /// @param originX 投げる所の x
    /// @param originY 投げる所の y
    /// @param originZ 投げる所の z
    /// @param directionX 水平の向きの x（長さは問わない。0 なら投げずに Idle へ）
    /// @param directionZ 水平の向きの z
    void Release(const RiverFlowField& field, float originX, float originY, float originZ, float directionX, float directionZ);
    /// @brief 糸を上げる（浮きを手元へ戻して Idle へ）。
    void Retrieve();
    /// @brief 進める。
    /// @param field     流れ
    /// @param anchorX   立っている所の x（糸の届く範囲の中心）
    /// @param anchorZ   立っている所の z
    /// @param deltaTime 経過時間（秒）
    void Update(const RiverFlowField& field, float anchorX, float anchorZ, float deltaTime);

private:
    void UpdateFlying(const RiverFlowField& field, float deltaTime);
    void UpdateDrifting(const RiverFlowField& field, float anchorX, float anchorZ, float deltaTime);

    FishingPhase m_phase = FishingPhase::Idle;
    float m_charge = 0.0f;
    float m_x = 0.0f;
    float m_y = 0.0f;
    float m_z = 0.0f;
    float m_velocityX = 0.0f;
    float m_velocityZ = 0.0f;
    float m_startX = 0.0f;
    float m_startY = 0.0f;
    float m_startZ = 0.0f;
    float m_targetX = 0.0f;
    float m_targetY = 0.0f;
    float m_targetZ = 0.0f;
    float m_flightTime = 0.0f;
    float m_flightDuration = 0.0f;
    float m_arcHeight = 0.0f;
    float m_floatSpeedScale = 1.0f;
};
