#pragma once

#include <cstdint>

/// @brief 当たりから放すまでの段階。
enum class BitePhase {
    Waiting,   ///< 浮きが流れていて、魚を待つ（つつきの合間も含む）
    Nibble,    ///< つつき（浮きが小さく揺れる。ここで合わせると空振り）
    Bite,      ///< 本当たり（浮きが沈む。合わせの窓の間）
    Reeling,   ///< 巻く（左を押している間だけ進む）
    Viewing,   ///< 手元で眺める（左で放す）
    Releasing, ///< 放した魚が水へ戻る
};

/// @brief 1 フレームの入力と、浮きの所の水（FishingBite::Update に渡す）。
struct BiteInput final {
    float m_deltaTime = 0.0f;     ///< 経過時間（秒）
    bool m_isFloatInWater = false; ///< 浮きが水に乗っているか（FishingCast の Drifting）
    float m_depth = 0.0f;         ///< 浮きの所の水深（m）
    float m_flowSpeed = 0.0f;     ///< 浮きの所の流れの速さ（m/s。焼いた流れのまま）
    bool m_isHookPressed = false; ///< このフレームに左を押したか（合わせる・放す）
    bool m_isReelDown = false;    ///< 左を押しているか（巻く）
    float m_weatherScale = 1.0f;  ///< 天気の、当たりの間隔の倍率（Weather::ComputeBiteIntervalScale。w6）
};

/// @brief 手の確かめで動かす、当たりのつまみ（段 f の f5。FishingBite::SetTuning に渡す。範囲の外は SetTuning が収める）。
struct BiteTuning final {
    float m_intervalScale = 1.0f;       ///< 当たりの間隔（e1）に掛ける倍率（0.1〜3）
    float m_hookWindowSeconds = 0.8f;   ///< 合わせの窓（秒。0.2〜3）
    float m_reelSecondsMin = 2.0f;      ///< 巻く長さの下（秒。0.5〜15）
    float m_reelSecondsMax = 5.0f;      ///< 巻く長さの上（秒。下〜15）
};

/// @brief 当たりから放すまでの決まり（D3D12 にも Scene にも触れない CPU の値。F2 の段 e。final_f2.md の e1〜e8）。
/// @note  待つ → つつき（0〜3 回）→ 本当たり → 約 0.8 秒の間に左で合わせる → 押している間だけ巻く（2〜5 秒）→ 眺める → 左で放す → 約 1 秒で水へ戻る。
///        つつきの間に合わせると空振り、本当たりを見逃すと見逃しで、どちらも浮きは流れたまま、次の当たりを待つ（e2）。糸は切れず、魚は逃げない。
///        乱数は種から作る（同じ種なら同じ結果。TestsG01 で試す）。
class FishingBite final {
public:
    static constexpr float kGoodIntervalMin = 10.0f;  ///< よい所の当たりの間隔（秒。e1）
    static constexpr float kGoodIntervalMax = 40.0f;
    static constexpr float kPoorIntervalMin = 60.0f;  ///< 悪い所の当たりの間隔（秒。e1）
    static constexpr float kPoorIntervalMax = 180.0f;
    static constexpr float kShallowDepth = 0.1f;      ///< これより浅いと一番悪い（m）
    static constexpr float kGoodDepth = 0.6f;         ///< これより深いと深さは一番よい（m）
    static constexpr float kCalmFlow = 0.3f;          ///< これより遅いと流れは一番よい（m/s）
    static constexpr float kRoughFlow = 1.5f;         ///< これより速いと一番悪い（m/s）
    static constexpr int kMaxNibbles = 3;             ///< つつきの回数の上限（0〜3 回を同じ割合で）
    static constexpr float kNibbleSeconds = 0.35f;    ///< 1 回のつつきの長さ（秒）
    static constexpr float kNibbleGapMin = 1.5f;      ///< つつきの合間（秒）
    static constexpr float kNibbleGapMax = 4.0f;
    static constexpr float kHookWindowSeconds = 0.8f; ///< 合わせの窓（秒）
    static constexpr float kReelSecondsMin = 2.0f;    ///< 巻く長さ（秒。魚ごと。e3）
    static constexpr float kReelSecondsMax = 5.0f;
    static constexpr float kReleaseSeconds = 1.0f;    ///< 放した魚が水へ戻る長さ（秒。e6）
    static constexpr float kMaxStepSeconds = 0.1f;    ///< 1 回の更新に使う時間の上限（秒）

    /// @param seed 乱数の種（どの値でもよい）
    explicit FishingBite(std::uint32_t seed = 1);

    /// @brief 水深と流れの速さから、所のよさ（0 が悪い、1 がよい）を決める（e1）。
    [[nodiscard]] static float ComputeSpotQuality(float depth, float flowSpeed);

    /// @brief つまみを替える（範囲の外と有限でない値は収める。次に引く間隔・窓・巻く長さから効く。合わせの窓は今の本当たりにも効く）。
    void SetTuning(const BiteTuning& tuning);
    [[nodiscard]] const BiteTuning& GetTuning() const { return m_tuning; }

    /// @brief 進める。
    void Update(const BiteInput& input);
    /// @brief 浮きを上げたか、水から出たときに呼ぶ（待つに戻し、魚を離す。巻く・眺める・放す間は何もしない）。
    void Reset();
    /// @brief 眺めている魚を持ち帰る（放さずに、待つに戻す。眺める間だけ効く。たき火で魚を焼く段の c1）。
    /// @return 眺める間で、持ち帰ったら true
    bool Keep();

    [[nodiscard]] BitePhase GetPhase() const { return m_phase; }
    /// @brief 魚を掛けた後か（巻く・眺める・放す。浮きは流さず、歩けない）。
    [[nodiscard]] bool IsFishHooked() const { return m_phase == BitePhase::Reeling || m_phase == BitePhase::Viewing || m_phase == BitePhase::Releasing; }
    /// @brief 放し終えたフレームだけ true（呼ぶ側が浮きを手元へ戻す）。
    [[nodiscard]] bool HasJustFinished() const { return m_hasJustFinished; }
    /// @brief 今の段階に入ってからの時間（秒）。
    [[nodiscard]] float GetPhaseTime() const { return m_phaseTime; }
    /// @brief 巻きの進み（0〜1）。
    [[nodiscard]] float GetReelProgress() const { return m_reelSeconds > 0.0f ? m_reelTime / m_reelSeconds : 0.0f; }
    /// @brief 放す進み（0〜1）。
    [[nodiscard]] float GetReleaseProgress() const { return m_phase == BitePhase::Releasing ? m_phaseTime / kReleaseSeconds : 0.0f; }
    /// @brief 今の魚の巻く長さ（秒）。
    [[nodiscard]] float GetReelSeconds() const { return m_reelSeconds; }
    /// @brief 次の出来事（つつきか本当たり）までの残り（秒。Waiting のときだけ意味がある）。
    [[nodiscard]] float GetTimeToNextEvent() const { return m_timeToNext; }
    /// @brief 空振りと見逃しの数（確かめ用）。
    [[nodiscard]] int GetMissCount() const { return m_missCount; }

private:
    /// @brief 0 以上 1 未満の乱数。
    [[nodiscard]] float NextRandom();
    /// @brief min〜max の乱数。
    [[nodiscard]] float RandomRange(float min, float max) { return min + (max - min) * NextRandom(); }
    /// @brief 新しい魚を待ち始める（当たりの間隔とつつきの回数を引く。間隔には天気の倍率も掛ける）。
    void StartWaiting(float quality, float weatherScale);
    void SetPhase(BitePhase phase);

    std::uint32_t m_state = 1;      ///< 乱数の状態（xorshift32）
    BiteTuning m_tuning;            ///< つまみ（既定は定数の値）
    BitePhase m_phase = BitePhase::Waiting;
    float m_phaseTime = 0.0f;
    float m_timeToNext = -1.0f;     ///< 次の出来事までの残り（負なら、まだ引いていない）
    int m_nibblesLeft = 0;          ///< 本当たりの前に残るつつきの数
    float m_reelSeconds = 0.0f;
    float m_reelTime = 0.0f;
    int m_missCount = 0;
    bool m_hasJustFinished = false;
};
