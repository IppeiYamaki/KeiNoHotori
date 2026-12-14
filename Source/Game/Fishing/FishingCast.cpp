#include "Game/Fishing/FishingCast.h"

#include <algorithm>
#include <cmath>

namespace {
    /// @brief 浮きが (x, z) へ進めるか（十分な水があり、糸が届く）。
    [[nodiscard]] bool CanDriftTo(const RiverFlowField& field, float x, float z, float anchorX, float anchorZ) {
        const RiverFlowSample sample = field.Sample(x, z);
        return sample.m_hasWater && sample.m_depth >= FishingCast::kMinFloatDepth && std::hypot(x - anchorX, z - anchorZ) <= FishingCast::kMaxLineLength;
    }
} // namespace

float FishingCast::ComputeFloatSpeed(float flowSpeed) {
    const float speed = std::max(flowSpeed, 0.0f);
    const float t = std::clamp((speed - kFastFlowStart) / (kFastFlowFull - kFastFlowStart), 0.0f, 1.0f);
    return std::min(speed, kFloatBaseSpeed) + kFloatFastExtra * t * t * (3.0f - 2.0f * t);
}

void FishingCast::BeginCharge() {
    if (m_phase == FishingPhase::Idle) {
        m_phase = FishingPhase::Charging;
        m_charge = 0.0f;
    }
}

void FishingCast::CancelCharge() {
    if (m_phase == FishingPhase::Charging) {
        m_phase = FishingPhase::Idle;
        m_charge = 0.0f;
    }
}

void FishingCast::Release(const RiverFlowField& field, float originX, float originY, float originZ, float directionX, float directionZ) {
    if (m_phase != FishingPhase::Charging) {
        return;
    }
    const float length = std::hypot(directionX, directionZ);
    if (!std::isfinite(length) || length <= 0.0f) {
        CancelCharge();
        return;
    }
    const float distance = kMinCastDistance + (kMaxCastDistance - kMinCastDistance) * m_charge;
    m_startX = originX;
    m_startY = originY;
    m_startZ = originZ;
    m_targetX = originX + directionX / length * distance;
    m_targetZ = originZ + directionZ / length * distance;
    const RiverFlowSample target = field.Sample(m_targetX, m_targetZ);
    m_targetY = target.m_hasWater ? target.m_surface : originY;
    m_x = originX;
    m_y = originY;
    m_z = originZ;
    m_velocityX = 0.0f;
    m_velocityZ = 0.0f;
    m_flightTime = 0.0f;
    m_flightDuration = kFlightBaseSeconds + kFlightSecondsPerMeter * distance;
    m_arcHeight = kArcHeightPerMeter * distance;
    m_charge = 0.0f;
    m_phase = FishingPhase::Flying;
}

void FishingCast::Retrieve() {
    m_phase = FishingPhase::Idle;
    m_charge = 0.0f;
    m_velocityX = 0.0f;
    m_velocityZ = 0.0f;
}

void FishingCast::Update(const RiverFlowField& field, float anchorX, float anchorZ, float deltaTime) {
    if (!std::isfinite(deltaTime) || deltaTime <= 0.0f) {
        return;
    }
    const float step = std::min(deltaTime, kMaxStepSeconds);
    switch (m_phase) {
    case FishingPhase::Charging:
        m_charge = std::min(m_charge + step / kChargeSeconds, 1.0f);
        break;
    case FishingPhase::Flying:
        UpdateFlying(field, step);
        break;
    case FishingPhase::Drifting:
        UpdateDrifting(field, anchorX, anchorZ, step);
        break;
    case FishingPhase::Idle:
        break;
    }
}

void FishingCast::UpdateFlying(const RiverFlowField& field, float deltaTime) {
    m_flightTime += deltaTime;
    const float t = std::min(m_flightTime / m_flightDuration, 1.0f);
    m_x = m_startX + (m_targetX - m_startX) * t;
    m_z = m_startZ + (m_targetZ - m_startZ) * t;
    m_y = m_startY + (m_targetY - m_startY) * t + m_arcHeight * 4.0f * t * (1.0f - t);
    if (t < 1.0f) {
        return;
    }
    const RiverFlowSample sample = field.Sample(m_x, m_z);
    if (sample.m_hasWater && sample.m_depth >= kMinFloatDepth) {
        m_y = sample.m_surface;
        m_phase = FishingPhase::Drifting;
    }
    else {
        Retrieve(); // 水の外に落ちたら、手元へ戻す
    }
}

void FishingCast::SetFloatSpeedScale(float scale) { m_floatSpeedScale = std::isfinite(scale) ? std::clamp(scale, 0.0f, 5.0f) : 1.0f; }

void FishingCast::UpdateDrifting(const RiverFlowField& field, float anchorX, float anchorZ, float deltaTime) {
    // 歩いて糸の届く長さより離れたら、自動で糸を上げる（e8。浮きは流れでは糸の長さの外へ出ない）
    if (std::hypot(m_x - anchorX, m_z - anchorZ) > kMaxLineLength + kLineSlack) {
        Retrieve();
        return;
    }
    const RiverFlowSample here = field.Sample(m_x, m_z);
    const float follow = 1.0f - std::exp(-kFlowFollowRate * deltaTime);
    const float flowSpeed = std::hypot(here.m_flowX, here.m_flowZ);
    const float speedScale = flowSpeed > 1e-5f ? ComputeFloatSpeed(flowSpeed) * m_floatSpeedScale / flowSpeed : 0.0f;
    m_velocityX += (here.m_flowX * speedScale - m_velocityX) * follow;
    m_velocityZ += (here.m_flowZ * speedScale - m_velocityZ) * follow;
    const float nextX = m_x + m_velocityX * deltaTime;
    const float nextZ = m_z + m_velocityZ * deltaTime;
    // まっすぐ進めなければ、岸に沿う向きだけ進み、止められた向きの速さを捨てる
    if (CanDriftTo(field, nextX, nextZ, anchorX, anchorZ)) {
        m_x = nextX;
        m_z = nextZ;
    }
    else if (CanDriftTo(field, nextX, m_z, anchorX, anchorZ)) {
        m_x = nextX;
        m_velocityZ = 0.0f;
    }
    else if (CanDriftTo(field, m_x, nextZ, anchorX, anchorZ)) {
        m_z = nextZ;
        m_velocityX = 0.0f;
    }
    else {
        m_velocityX = 0.0f;
        m_velocityZ = 0.0f;
    }
    const RiverFlowSample sample = field.Sample(m_x, m_z);
    if (sample.m_hasWater) {
        m_y = sample.m_surface;
    }
}
