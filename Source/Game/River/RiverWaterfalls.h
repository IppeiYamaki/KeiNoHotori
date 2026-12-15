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

    /// @brief 低い段の薄い幕（③。2026-12-11 のユーザーの頼み「川の段差になってるところの流れてる水が薄すぎて…ただの坂みたいに見える」）:
    ///        落差 kThinMinDrop〜kMinDrop の段。すぐ隣の下がりは kThinFirstDrop 以上で見る（低い段は 1 枡目の下がりが小さい）。
    inline constexpr float kThinMinDrop = 0.4f;
    inline constexpr float kThinFirstDrop = 0.2f;
    /// @brief 低い段の幕の量（kThinMinDrop で kThinMinAmount、kMinDrop で kThinMaxAmount。間は線形）。
    ///        2026-12-12 のユーザーの答え「もっと薄く」で 0.15〜0.35 から下げた。
    inline constexpr float kThinMinAmount = 0.03f;
    inline constexpr float kThinMaxAmount = 0.12f;
    /// @brief 低い段の幕の、滝つぼの泡と霧の強さ（しぶきの粒は出さない。しぶきは RiverSpray の線が出す）。
    ///        2026-12-12 のユーザーの答え「滝つぼの泡の丸い塊を弱く」で、どちらも 0.3 から下げた。
    inline constexpr float kThinFoamStrength = 0.1f;
    inline constexpr float kThinMistStrength = 0.15f;
    /// @brief 低い段の幕の覆いの濃さ（FW12 の WaterfallLook::m_density。1 で大きい滝と同じ。下げると穴が増え、後ろが透けて筋が残る）。
    ///        2026-12-12 のユーザーの答え「もっと薄く。後ろが透けて筋が見えるくらいに」。
    inline constexpr float kThinDensity = 0.35f;

    /// @brief 落ち口を見つける（水面が kReach 枡以内で minDrop 以上下がり、すぐ隣から firstDrop 以上下がり始め、上が平らな枡を落ち口とし、
    ///        同じ落ちる向き・同じ高さで横に並ぶ枡を 1 本の線にまとめる。線は落ち口の枡の、落ちる向きの縁に置く）。
    [[nodiscard]] std::vector<WaterfallLip> ComputeLips(const ValleyData& data, float minDrop = kMinDrop, float firstDrop = kFlatTolerance);
    /// @brief 大きい滝の線から、低い段の幕を置かない距離（m。大きい滝の滝つぼの縁で、上流へ向いた段を拾った）。
    inline constexpr float kThinBigClearance = 6.0f;
    /// @brief 同じ段とみなす幅（m）。落ちる向きに kThinMergeDepth 以内で、横の隙間が kThinMergeGap 以内の低い段の線は 1 本にまとめる
    ///        （1 つの段が 2 行に分かれた物や、同じ行で途切れた物。落差の大きい方を残し、線を横に伸ばす）。
    inline constexpr float kThinMergeDepth = 1.5f;
    inline constexpr float kThinMergeGap = 3.0f;
    /// @brief 低い段の落ち口（落差 kThinMinDrop 以上 kMinDrop 未満で、ComputeLips の滝の線から kThinBigClearance より離れた物。同じ段は 1 本にまとめる）。
    [[nodiscard]] std::vector<WaterfallLip> ComputeThinLips(const ValleyData& data);
    /// @brief 低い段の落差から量（kThinMinAmount〜kThinMaxAmount）。
    [[nodiscard]] float ComputeThinAmount(float drop);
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
