#pragma once

#include <vector>

#include "Engine/Utility/Math/Vector3.h"
#include "Game/River/ValleyData.h"

/// @brief 滝 1 本の落ち口（谷の水位から見つける。FW12 の Waterfall に渡す。計画 plan_ws5.md の W1）。
struct WaterfallLip final {
    Engine::Vector3 m_start;     ///< 落ち口の線の始まり（y は落ち口の水面の高さ）
    Engine::Vector3 m_end;       ///< 落ち口の線の終わり
    Engine::Vector3 m_direction; ///< 落ちる向き（水平。長さ 1）
    float m_poolHeight = 0.0f;   ///< 滝つぼの水面の高さ
    float m_drop = 0.0f;         ///< 落差（m）
};

/// @brief 谷の水位から、滝の落ち口を見つける（D3D12 にも Scene にも触れない CPU の値。ws5）。
namespace RiverWaterfalls {
    /// @brief 落ち口とみなす落差（m）と、落ちる先を見る枡の数。
    inline constexpr float kMinDrop = 3.0f;
    inline constexpr int kReach = 3;
    /// @brief 落ち口の上（落ちる向きの逆）が平らとみなす水位の差（m）と、滝つぼの水面が落ち着いたとみなす隣どうしの差（m）。
    inline constexpr float kFlatTolerance = 0.5f;
    inline constexpr float kPoolTolerance = 0.3f;
    /// @brief 量を決める落差（m）: kMinDrop で kMinAmount、kFullAmountDrop 以上で 1。
    inline constexpr float kMinAmount = 0.5f;
    inline constexpr float kFullAmountDrop = 10.0f;

    /// @brief 落ち口を見つける（水面が kReach 枡以内で kMinDrop 以上下がり、すぐ隣から下がり始め、上が平らな枡を落ち口とし、
    ///        同じ落ちる向き・同じ高さで横に並ぶ枡を 1 本の線にまとめる。線は落ち口の枡の、落ちる向きの縁に置く）。
    [[nodiscard]] std::vector<WaterfallLip> ComputeLips(const ValleyData& data);
    /// @brief 滝ごとの幕の見た目（FW12 の Waterfall::SetLook に渡す）: 筋の大きさ = clamp(kStreakBase + 落差 × kStreakPerMeter, kStreakMin, 1)、
    ///        白い水の色の倍率 = clamp(kColorBase + 落差 × kColorPerMeter, kColorMin, 1)。低い滝ほど筋を細かくし、少し暗くして、平らな白い四角に見えにくくする。
    ///        18 m の滝は 1（FW12 の既定のまま）、4 m は 0.51・0.88、3 m は 0.47・0.86。撮り直しの絵を見て決めた値。
    inline constexpr float kStreakBase = 0.35f;
    inline constexpr float kStreakPerMeter = 0.04f;
    inline constexpr float kStreakMin = 0.45f;
    inline constexpr float kColorBase = 0.8f;
    inline constexpr float kColorPerMeter = 0.02f;
    inline constexpr float kColorMin = 0.85f;

    /// @brief 落差から量（kMinAmount〜1）。
    [[nodiscard]] float ComputeAmount(float drop);
    /// @brief 落差から筋の大きさの倍率（kStreakMin〜1。落差が数でなければ 1）。
    [[nodiscard]] float ComputeStreakScale(float drop);
    /// @brief 落差から白い水の色の倍率（kColorMin〜1。落差が数でなければ 1）。
    [[nodiscard]] float ComputeColorScale(float drop);
} // namespace RiverWaterfalls
