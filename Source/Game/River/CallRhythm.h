#pragma once

#include <algorithm>
#include <cstdint>

/// @brief 鳴く間の決まりで使う乱数（線形合同法。種が同じなら同じ並び）。
class RhythmRandom final {
public:
    explicit RhythmRandom(std::uint32_t seed) : m_state(seed) {}

    /// @brief 0 以上 1 未満の乱数。
    [[nodiscard]] float Next() {
        m_state = m_state * 1664525u + 1013904223u;
        return static_cast<float>(m_state >> 8) / static_cast<float>(1u << 24);
    }
    /// @brief min 以上 max 未満の乱数。
    [[nodiscard]] float Range(float min, float max) { return min + (max - min) * Next(); }

private:
    std::uint32_t m_state;
};

/// @brief 1 回ずつ鳴く声の、鳴く時と黙る時の決まり（秒は実の秒）。
struct CallPattern final {
    int m_minCalls = 1;               ///< 鳴く時に続けて鳴く回数
    int m_maxCalls = 4;
    float m_minGap = 2.0f;            ///< 鳴く時の中の、声と声の間
    float m_maxGap = 8.0f;
    float m_shortRestChance = 1.0f;   ///< 黙る時に、短い方の幅を選ぶ割合（0〜1）
    float m_shortRestMin = 40.0f;     ///< 黙る時の短い方の幅
    float m_shortRestMax = 120.0f;
    float m_longRestMin = 150.0f;     ///< 黙る時の長い方の幅
    float m_longRestMax = 360.0f;
};

/// @brief 1 回ずつ鳴く声の鳴く時を決める（D3D12 にも Scene にも触れない CPU の決まり。計画 plan_bird_calls.md の B1）。
/// @note  ユーザーの言葉「連続して泣いたりたまにしか鳴かなかったりしてください」。鳴く時（1〜4 回を続けて）と、黙る時（短い・長いが混じる）を交互にする。
///        始めは黙る時の途中から始める（開いてすぐ全部の声が鳴かないように）。
class CallRhythm final {
public:
    /// @param pattern 鳴く時と黙る時の決まり
    /// @param seed    乱数の種
    CallRhythm(const CallPattern& pattern, std::uint32_t seed) : m_pattern(pattern), m_random(seed) { m_timer = NextRest() * m_random.Range(0.2f, 0.6f); }

    /// @brief 時を進める。
    /// @param deltaTime 進める秒（負なら 0）
    /// @return 今、1 回鳴くなら true（1 回の呼び出しで鳴くのは 1 回まで）
    [[nodiscard]] bool Advance(float deltaTime) {
        m_timer -= std::max(deltaTime, 0.0f);
        if (m_timer > 0.0f) {
            return false;
        }
        m_isBurstStart = m_callsLeft == 0;
        if (m_isBurstStart) {
            const int span = std::max(m_pattern.m_maxCalls - m_pattern.m_minCalls + 1, 1);
            m_callsLeft = m_pattern.m_minCalls + std::min(static_cast<int>(m_random.Next() * static_cast<float>(span)), span - 1);
        }
        --m_callsLeft;
        m_timer = m_callsLeft > 0 ? m_random.Range(m_pattern.m_minGap, m_pattern.m_maxGap) : NextRest();
        return true;
    }
    /// @brief 今の声が、鳴く時の 1 回目か（鳴く向きと大きさを選び直す）。Advance が true を返した後に見る。
    [[nodiscard]] bool IsBurstStart() const { return m_isBurstStart; }
    /// @brief 次に鳴くまでの秒。
    [[nodiscard]] float GetTimer() const { return m_timer; }
    /// @brief 鳴く向きや大きさに使う乱数。
    [[nodiscard]] RhythmRandom& GetRandom() { return m_random; }

private:
    [[nodiscard]] float NextRest() {
        if (m_random.Next() < m_pattern.m_shortRestChance) {
            return m_random.Range(m_pattern.m_shortRestMin, m_pattern.m_shortRestMax);
        }
        return m_random.Range(m_pattern.m_longRestMin, m_pattern.m_longRestMax);
    }

    CallPattern m_pattern;
    RhythmRandom m_random;
    float m_timer = 0.0f;
    int m_callsLeft = 0;
    bool m_isBurstStart = false;
};

/// @brief ループの声（朝の小鳥）の、にぎやかな時と静かな時を交互にする決まり（計画 plan_bird_calls.md の Q1 A）。
/// @note  大きさの割合は kFadeSeconds かけて 0 と 1 の間を動かす。静かな時の長さには倍率を掛けられる（朝は短く）。
class ChorusRhythm final {
public:
    /// @brief にぎやかな時と静かな時の幅（秒）と、入れ替える秒。
    static constexpr float kBusyMin = 15.0f;
    static constexpr float kBusyMax = 60.0f;
    static constexpr float kQuietMin = 30.0f;
    static constexpr float kQuietMax = 180.0f;
    static constexpr float kFadeSeconds = 3.0f;

    /// @param seed 乱数の種（にぎやかな時の途中から始める）
    explicit ChorusRhythm(std::uint32_t seed) : m_random(seed) { m_timer = m_random.Range(kBusyMin, kBusyMax) * 0.5f; }

    /// @brief 時を進め、今の大きさの割合（0〜1）を返す。
    /// @param deltaTime  進める秒（負なら 0）
    /// @param quietScale 次に始める静かな時の長さの倍率（朝は 0.5、ほかは 1）
    [[nodiscard]] float Advance(float deltaTime, float quietScale) {
        const float step = std::max(deltaTime, 0.0f);
        m_timer -= step;
        if (m_timer <= 0.0f) {
            m_isBusy = !m_isBusy;
            m_timer = m_isBusy ? m_random.Range(kBusyMin, kBusyMax) : m_random.Range(kQuietMin, kQuietMax) * std::max(quietScale, 0.0f);
        }
        const float target = m_isBusy ? 1.0f : 0.0f;
        const float change = step / kFadeSeconds;
        m_level = m_level < target ? std::min(m_level + change, target) : std::max(m_level - change, target);
        return m_level;
    }
    /// @brief にぎやかな時か。
    [[nodiscard]] bool IsBusy() const { return m_isBusy; }

private:
    RhythmRandom m_random;
    float m_timer = 0.0f;
    float m_level = 1.0f;
    bool m_isBusy = true;
};
