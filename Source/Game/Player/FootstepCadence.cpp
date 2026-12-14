#include "Game/Player/FootstepCadence.h"

#include <algorithm>
#include <cmath>

bool FootstepCadence::Update(float deltaTime, bool isMoving, bool isRunning) {
    if (!std::isfinite(deltaTime) || deltaTime <= 0.0f) {
        return false;
    }
    if (!isMoving) {
        m_wasMoving = false;
        return false;
    }
    const float interval = isRunning ? kRunInterval : kWalkInterval;
    if (!m_wasMoving) {
        m_wasMoving = true;
        m_timeToStep = interval * 0.5f;
    }
    m_timeToStep = std::min(m_timeToStep, interval); // 歩きから走りに変えたら、すぐ短い間にする
    m_timeToStep -= std::min(deltaTime, kMaxStepSeconds);
    if (m_timeToStep > 0.0f) {
        return false;
    }
    m_timeToStep += interval;
    m_isStone = !m_isStone;
    ++m_stepCount;
    return true;
}

namespace {
    /// @brief 歩の数の決まりの乱数（0〜1）。
    [[nodiscard]] float StepRandom(std::uint32_t step, std::uint32_t salt) {
        std::uint32_t h = step * 2654435761u + salt * 0x9E3779B9u;
        h ^= h >> 15;
        h *= 2246822519u;
        h ^= h >> 13;
        return static_cast<float>(h & 0xFFFFu) / 65535.0f;
    }
} // namespace

FootstepSurface FootstepCadence::ChooseSurface(float waterDepth, float shoreDistance, std::uint32_t stepCount) {
    if (waterDepth > kWaterStepDepth) {
        return FootstepSurface::Water;
    }
    if (shoreDistance <= kStoneShoreDistance) {
        return FootstepSurface::Stone;
    }
    return StepRandom(stepCount, 1) < 0.5f ? FootstepSurface::Leaves : FootstepSurface::Soil;
}

std::uint32_t FootstepCadence::ChooseVariant(std::uint32_t stepCount) {
    // 前の歩の番号に 1〜3 を足す（同じ番号を続けない）
    std::uint32_t variant = 0;
    for (std::uint32_t i = 1; i <= stepCount; ++i) {
        variant = (variant + 1 + static_cast<std::uint32_t>(StepRandom(i, 2) * 2.999f)) % kVariantCount;
    }
    return variant;
}
