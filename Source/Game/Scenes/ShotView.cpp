#include "Game/Scenes/ShotView.h"

#include <cmath>
#include <cstring>

#include "Game/Camp/CampLayout.h"

namespace ShotViews {
    std::optional<int> ParseIndex(const char* value) {
        if (value == nullptr || std::strlen(value) != 1 || value[0] < '1' || value[0] > static_cast<char>('0' + kViewCount)) {
            return std::nullopt;
        }
        return value[0] - '0';
    }

    std::optional<ShotView> Compute(int index, const WalkPosition& start, float startYaw, float startPitch) {
        switch (index) {
        case 1:
            return ShotView{ start, startYaw, startPitch };
        case 2:
            return kStepsView;
        case 3:
            return kSmallFallsView;
        case 4:
            return kPlungeView;
        case 5:
            return kRootView;
        case 6:
            return kMushroomView;
        case 7: {
            // タープの真ん中から、短い辺の向きの −（たき火と反対）へ 6.5 m 離れ、真ん中を向く
            const CampTarpLayout tarp = CampLayout::ComputeTarp(CampLayout::GetValleyCenter());
            const float awayX = -std::cos(tarp.m_yaw);
            const float awayZ = std::sin(tarp.m_yaw);
            const WalkPosition eye{ tarp.m_center.m_x + awayX * 6.5f, tarp.m_center.m_z + awayZ * 6.5f };
            return ShotView{ eye, std::atan2(-awayX, -awayZ), 0.12f };
        }
        case 8: {
            // タープの真ん中から、短い辺の向きの −（テントと反対。たき火と森の方）を、30° ほど見上げる
            const CampTarpLayout tarp = CampLayout::ComputeTarp(CampLayout::GetValleyCenter());
            return ShotView{ tarp.m_center, std::atan2(-std::cos(tarp.m_yaw), std::sin(tarp.m_yaw)), -0.5f };
        }
        default:
            return std::nullopt;
        }
    }
} // namespace ShotViews
