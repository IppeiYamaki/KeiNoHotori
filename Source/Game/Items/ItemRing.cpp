#include "Game/Items/ItemRing.h"

#include <cmath>

void ItemRing::AddMotion(const Engine::Vector2& motion) {
    m_offset = Engine::Vector2(m_offset.x + motion.x, m_offset.y + motion.y);
    const float length = std::hypot(m_offset.x, m_offset.y);
    if (length > kMaxRadius) {
        m_offset = Engine::Vector2(m_offset.x * (kMaxRadius / length), m_offset.y * (kMaxRadius / length));
    }
}

std::optional<HeldItem> ItemRing::Select(const Engine::Vector2& offset) {
    if (!(std::hypot(offset.x, offset.y) >= kSelectRadius)) {
        return std::nullopt;
    }
    // 真上から右回りの角度（画面は y が下なので、上は −y）
    float degrees = std::atan2(offset.x, -offset.y) * 180.0f / 3.14159265f;
    if (degrees < 0.0f) {
        degrees += 360.0f;
    }
    if (degrees < 60.0f || degrees >= 300.0f) {
        return HeldItem::Hand;
    }
    return degrees < 180.0f ? HeldItem::Rod : HeldItem::Flashlight;
}

float ItemRing::GetSectorAngleDegrees(HeldItem item) {
    switch (item) {
    case HeldItem::Rod:
        return 120.0f;
    case HeldItem::Flashlight:
        return 240.0f;
    case HeldItem::Hand:
        break;
    }
    return 0.0f;
}
