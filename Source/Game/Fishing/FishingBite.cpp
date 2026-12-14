#include "Game/Fishing/FishingBite.h"

#include <algorithm>
#include <cmath>

namespace {
    [[nodiscard]] float SmoothStep(float edge0, float edge1, float value) {
        const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    /// @brief 有限なら min〜max に収め、有限でなければ fallback。
    [[nodiscard]] float ClampFinite(float value, float min, float max, float fallback) { return std::isfinite(value) ? std::clamp(value, min, max) : fallback; }

    // つまみの既定は、定数と同じ値にする
    static_assert(BiteTuning{}.m_hookWindowSeconds == FishingBite::kHookWindowSeconds);
    static_assert(BiteTuning{}.m_reelSecondsMin == FishingBite::kReelSecondsMin);
    static_assert(BiteTuning{}.m_reelSecondsMax == FishingBite::kReelSecondsMax);
} // namespace

FishingBite::FishingBite(std::uint32_t seed) {
    // 近い種（1、2、3 …）でも最初の乱数がばらけるように、種を混ぜてから使う（murmur3 の仕上げの混ぜ方）
    std::uint32_t mixed = seed + 0x9E3779B9u;
    mixed ^= mixed >> 16;
    mixed *= 0x85EBCA6Bu;
    mixed ^= mixed >> 13;
    mixed *= 0xC2B2AE35u;
    mixed ^= mixed >> 16;
    m_state = mixed == 0 ? 0x9E3779B9u : mixed;
}

float FishingBite::ComputeSpotQuality(float depth, float flowSpeed) {
    const float depthScore = SmoothStep(kShallowDepth, kGoodDepth, depth);
    const float calmScore = 1.0f - SmoothStep(kCalmFlow, kRoughFlow, std::max(flowSpeed, 0.0f));
    return depthScore * calmScore;
}

void FishingBite::SetTuning(const BiteTuning& tuning) {
    const BiteTuning defaults;
    m_tuning.m_intervalScale = ClampFinite(tuning.m_intervalScale, 0.1f, 3.0f, defaults.m_intervalScale);
    m_tuning.m_hookWindowSeconds = ClampFinite(tuning.m_hookWindowSeconds, 0.2f, 3.0f, defaults.m_hookWindowSeconds);
    m_tuning.m_reelSecondsMin = ClampFinite(tuning.m_reelSecondsMin, 0.5f, 15.0f, defaults.m_reelSecondsMin);
    m_tuning.m_reelSecondsMax = ClampFinite(tuning.m_reelSecondsMax, m_tuning.m_reelSecondsMin, 15.0f, std::max(defaults.m_reelSecondsMax, m_tuning.m_reelSecondsMin));
}

float FishingBite::NextRandom() {
    m_state ^= m_state << 13;
    m_state ^= m_state >> 17;
    m_state ^= m_state << 5;
    return static_cast<float>(m_state >> 8) / 16777216.0f;
}

void FishingBite::SetPhase(BitePhase phase) {
    m_phase = phase;
    m_phaseTime = 0.0f;
}

bool FishingBite::Keep() {
    if (m_phase != BitePhase::Viewing) {
        return false;
    }
    SetPhase(BitePhase::Waiting);
    m_timeToNext = -1.0f;
    m_nibblesLeft = 0;
    m_reelSeconds = 0.0f;
    m_reelTime = 0.0f;
    m_hasJustFinished = true;
    return true;
}

void FishingBite::StartWaiting(float quality, float weatherScale) {
    SetPhase(BitePhase::Waiting);
    const float q = std::clamp(quality, 0.0f, 1.0f);
    const float minSeconds = kPoorIntervalMin + (kGoodIntervalMin - kPoorIntervalMin) * q;
    const float maxSeconds = kPoorIntervalMax + (kGoodIntervalMax - kPoorIntervalMax) * q;
    m_timeToNext = RandomRange(minSeconds, maxSeconds) * m_tuning.m_intervalScale * std::clamp(weatherScale, 0.1f, 3.0f);
    m_nibblesLeft = std::min(static_cast<int>(NextRandom() * static_cast<float>(kMaxNibbles + 1)), kMaxNibbles);
}

void FishingBite::Reset() {
    if (IsFishHooked()) {
        return;
    }
    SetPhase(BitePhase::Waiting);
    m_timeToNext = -1.0f;
    m_nibblesLeft = 0;
}

void FishingBite::Update(const BiteInput& input) {
    m_hasJustFinished = false;
    if (!std::isfinite(input.m_deltaTime) || input.m_deltaTime <= 0.0f) {
        return;
    }
    const float step = std::min(input.m_deltaTime, kMaxStepSeconds);
    m_phaseTime += step;
    switch (m_phase) {
    case BitePhase::Waiting:
        if (!input.m_isFloatInWater) {
            m_timeToNext = -1.0f; // 浮きが水に無い間は数えない（次に水に乗ったとき引き直す）
            return;
        }
        if (m_timeToNext < 0.0f) {
            StartWaiting(ComputeSpotQuality(input.m_depth, input.m_flowSpeed), input.m_weatherScale);
            return;
        }
        m_timeToNext -= step;
        if (m_timeToNext <= 0.0f) {
            SetPhase(m_nibblesLeft > 0 ? BitePhase::Nibble : BitePhase::Bite);
        }
        return;
    case BitePhase::Nibble:
        if (!input.m_isFloatInWater) {
            Reset();
            return;
        }
        if (input.m_isHookPressed) {
            ++m_missCount; // 空振り: 魚は離れ、すぐ次を待つ（e2）
            StartWaiting(ComputeSpotQuality(input.m_depth, input.m_flowSpeed), input.m_weatherScale);
            return;
        }
        if (m_phaseTime >= kNibbleSeconds) {
            --m_nibblesLeft;
            SetPhase(BitePhase::Waiting);
            m_timeToNext = RandomRange(kNibbleGapMin, kNibbleGapMax);
        }
        return;
    case BitePhase::Bite:
        if (!input.m_isFloatInWater) {
            Reset();
            return;
        }
        if (input.m_isHookPressed) {
            SetPhase(BitePhase::Reeling);
            m_reelSeconds = RandomRange(m_tuning.m_reelSecondsMin, m_tuning.m_reelSecondsMax);
            m_reelTime = 0.0f;
            return;
        }
        if (m_phaseTime >= m_tuning.m_hookWindowSeconds) {
            ++m_missCount; // 見逃し（e2）
            StartWaiting(ComputeSpotQuality(input.m_depth, input.m_flowSpeed), input.m_weatherScale);
        }
        return;
    case BitePhase::Reeling:
        if (input.m_isReelDown) {
            m_reelTime = std::min(m_reelTime + step, m_reelSeconds);
        }
        if (m_reelTime >= m_reelSeconds) {
            SetPhase(BitePhase::Viewing);
        }
        return;
    case BitePhase::Viewing:
        if (input.m_isHookPressed) {
            SetPhase(BitePhase::Releasing);
        }
        return;
    case BitePhase::Releasing:
        if (m_phaseTime >= kReleaseSeconds) {
            SetPhase(BitePhase::Waiting);
            m_timeToNext = -1.0f;
            m_nibblesLeft = 0;
            m_reelSeconds = 0.0f;
            m_reelTime = 0.0f;
            m_hasJustFinished = true;
        }
        return;
    }
}
