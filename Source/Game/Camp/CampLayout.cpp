#include "Game/Camp/CampLayout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <utility>

namespace {
    /// @brief 置く物の表（台にする物は、上に載せる物より前に書く）。高さと半径は、モデルの箱の大きさから決めた。
    /// @note  並べ方は計画 plan_campfire.md（2026-11-26）: 椅子 3 つはたき火から kChairRingRadius の輪に、火を向いて置き、低いテーブルは椅子の横に置く。
    ///        料理の物（調理台、棚、クーラー、かご、収納箱）は、テントの前の右に、火から 5 m 以上離してまとめる。
    ///        椅子とテーブルの位置は、たき火（右 kFireRight、前 kFireForward）から、入口の向きで測った角度（右回りが正）と距離で決めた値（下の値は計算した結果）
    constexpr std::array kItems{
        CampItem{ "Models/Camp/01_Bell_tent.glb", 0.0f, 0.0f, 0.0f, 1.75f },
        // 低いテーブル（火から 95°、2.4 m。火の方を向く）とランタンと食器
        CampItem{ "Models/Camp/02_Folding_wood_low_table.glb", 0.891f, 5.291f, -85.0f, 0.5f, -1, 0.417f },
        CampItem{ "Models/Camp/10_Camp_lantern.glb", 0.891f, 5.291f, -85.0f, 0.0f, 1 },
        CampItem{ "Models/Camp/12_Enamel_mugs_and_tableware.glb", 0.891f, 5.291f, -85.0f, 0.0f, 1 },
        // 椅子（火から 130°・230°・0°、1.8 m。火を向く）
        CampItem{ "Models/Camp/03_Armrest_chair.glb", -0.121f, 4.343f, -50.0f, 0.42f },
        CampItem{ "Models/Camp/03_Armrest_chair.glb", -2.879f, 4.343f, 50.0f, 0.42f },
        CampItem{ "Models/Camp/04_Patterned_low_chair.glb", -1.5f, 7.3f, 180.0f, 0.33f },
        // 料理の場所（テントの前の右にまとめる）
        CampItem{ "Models/Camp/05_Ivory_hard_cooler.glb", 4.6f, 2.8f, -15.0f, 0.42f },
        CampItem{ "Models/Camp/09_Woven_rattan_basket.glb", 3.5f, 3.2f, 0.0f, 0.2f },
        CampItem{ "Models/Camp/06_Stackable_storage_trunk.glb", 2.6f, 0.9f, -10.0f, 0.3f },
        CampItem{ "Models/Camp/08_Wood_prep_side_table.glb", 3.2f, 2.3f, -20.0f, 0.36f, -1, 0.665f },
        CampItem{ "Models/Camp/11_Bottles_and_water_jug.glb", 3.2f, 2.3f, -20.0f, 0.0f, 10 },
        CampItem{ "Models/Camp/07_Three_tier_wood_camp_shelf.glb", 4.4f, 1.3f, -60.0f, 0.4f, -1, 0.917f },
        CampItem{ "Models/Camp/13_Camping_cookware_set.glb", 4.4f, 1.3f, -60.0f, 0.0f, 12 },
    };

    /// @brief 始まりの位置（テントから入口の外を向いて右へ、前へ。m。テントと、たき火を囲む椅子の間）。
    constexpr float kStartRight = -1.5f;
    constexpr float kStartForward = 2.3f;

    /// @brief 椅子の前の立つ所を探す（CampLayout::ComputeSeats の説明のとおり）。
    [[nodiscard]] std::optional<WalkPosition> FindSeatStand(const ValleyWalkRules& rules, const CampSeat& seat) {
        for (int degrees = 0; degrees <= CampLayout::kSeatStandMaxDegrees; degrees += CampLayout::kSeatStandDegreeStep) {
            std::optional<WalkPosition> best;
            float bestClearance = CampLayout::kSeatStandClearance;
            for (const int side : { 1, -1 }) {
                const float angle = seat.m_yaw + static_cast<float>(degrees * side) * std::numbers::pi_v<float> / 180.0f;
                for (int centimeters = CampLayout::kSeatStandMinCentimeters; centimeters <= CampLayout::kSeatStandMaxCentimeters; ++centimeters) {
                    const float distance = static_cast<float>(centimeters) * 0.01f;
                    const WalkPosition candidate{ seat.m_x + std::sin(angle) * distance, seat.m_z + std::cos(angle) * distance };
                    const float clearance = rules.ComputeObstacleClearance(candidate);
                    if (clearance >= bestClearance && (!best.has_value() || clearance > bestClearance) && rules.CanStandAt(candidate)) {
                        best = candidate;
                        bestClearance = clearance;
                    }
                }
            }
            if (best.has_value()) {
                return best;
            }
        }
        return std::nullopt;
    }

    /// @brief テントの真ん中から、入口の向きで測った位置を、谷の上の位置にする。
    [[nodiscard]] WalkPosition ToValley(const WalkPosition& center, float right, float forward) {
        const float sinYaw = std::sin(CampLayout::kFacingYaw);
        const float cosYaw = std::cos(CampLayout::kFacingYaw);
        // 前は (sin, cos)、右は (cos, -sin)（FirstPersonWalker と同じ向きの決まり）
        return { center.m_x + right * cosYaw + forward * sinYaw, center.m_z - right * sinYaw + forward * cosYaw };
    }
} // namespace

std::span<const CampItem> CampLayout::GetItems() { return kItems; }

std::vector<CampPlacement> CampLayout::ComputePlacements(const ValleyWalkRules& rules, const WalkPosition& center) {
    std::vector<CampPlacement> placements;
    placements.reserve(kItems.size());
    for (const CampItem& item : kItems) {
        const WalkPosition position = ToValley(center, item.m_right, item.m_forward);
        float y = 0.0f;
        if (item.m_parent >= 0 && static_cast<std::size_t>(item.m_parent) < placements.size()) {
            y = placements[static_cast<std::size_t>(item.m_parent)].m_y + kItems[static_cast<std::size_t>(item.m_parent)].m_topHeight;
        }
        else {
            // 坂で脚が浮かないように、真ん中と、当たりの円の 4 点のうち一番低い地面に置く
            y = rules.SampleHeight(position);
            for (const auto& [dx, dz] : { std::pair{ 1.0f, 0.0f }, std::pair{ -1.0f, 0.0f }, std::pair{ 0.0f, 1.0f }, std::pair{ 0.0f, -1.0f } }) {
                y = std::min(y, rules.SampleHeight(WalkPosition{ position.m_x + dx * item.m_radius, position.m_z + dz * item.m_radius }));
            }
        }
        placements.push_back({ item.m_path, position.m_x, y, position.m_z, kFacingYaw + item.m_yawDegrees * std::numbers::pi_v<float> / 180.0f });
    }
    return placements;
}

std::vector<WalkObstacle> CampLayout::ComputeObstacles(const WalkPosition& center) {
    std::vector<WalkObstacle> obstacles;
    // たき火（石の輪の外まで）
    const WalkPosition fire = ComputeFire(center);
    obstacles.push_back({ fire.m_x, fire.m_z, kFireObstacleRadius });
    for (const CampItem& item : kItems) {
        if (item.m_radius > 0.0f) {
            const WalkPosition position = ToValley(center, item.m_right, item.m_forward);
            obstacles.push_back({ position.m_x, position.m_z, item.m_radius });
        }
    }
    // タープの柱（問 7 の A）
    for (const WalkPosition& pole : ComputeTarp(center).m_poles) {
        obstacles.push_back({ pole.m_x, pole.m_z, kTarpPoleRadius });
    }
    return obstacles;
}

CampTarpLayout CampLayout::ComputeTarp(const WalkPosition& center) {
    CampTarpLayout tarp;
    tarp.m_center = ToValley(center, kTarpRight, kTarpForward);
    tarp.m_halfLength = kTarpHalfLength;
    tarp.m_halfWidth = kTarpHalfWidth;
    // 長い辺の向き: 入口の向きの並び（右・前）で (sin, cos)、短い辺は (cos, −sin)
    const float axis = kTarpAxisDegrees * std::numbers::pi_v<float> / 180.0f;
    const float alongRight = std::sin(axis);
    const float alongForward = std::cos(axis);
    const WalkPosition alongEnd = ToValley(center, kTarpRight + alongRight, kTarpForward + alongForward);
    tarp.m_yaw = std::atan2(alongEnd.m_x - tarp.m_center.m_x, alongEnd.m_z - tarp.m_center.m_z);
    std::size_t i = 0;
    for (const float sa : { -1.0f, 1.0f }) {
        for (const float sb : { -1.0f, 1.0f }) {
            tarp.m_poles[i++] = ToValley(center, kTarpRight + alongRight * sa * kTarpHalfLength + alongForward * sb * kTarpHalfWidth,
                kTarpForward + alongForward * sa * kTarpHalfLength - alongRight * sb * kTarpHalfWidth);
        }
    }
    return tarp;
}

WalkPosition CampLayout::ComputeStart(const WalkPosition& center) { return ToValley(center, kStartRight, kStartForward); }

WalkPosition CampLayout::ComputeFire(const WalkPosition& center) { return ToValley(center, kFireRight, kFireForward); }

WalkPosition CampLayout::ComputeTentEntrance(const WalkPosition& center) { return ToValley(center, 0.0f, 2.3f); }

std::vector<CampSeat> CampLayout::ComputeSeats(const ValleyWalkRules& rules, const WalkPosition& center) {
    std::vector<CampSeat> seats;
    const std::vector<CampPlacement> placements = ComputePlacements(rules, center);
    for (const CampPlacement& placement : placements) {
        const std::string_view path = placement.m_path;
        const bool isArmrest = path.find("03_Armrest_chair") != std::string_view::npos;
        const bool isLow = path.find("04_Patterned_low_chair") != std::string_view::npos;
        if (!isArmrest && !isLow) {
            continue;
        }
        CampSeat seat;
        seat.m_x = placement.m_x;
        seat.m_z = placement.m_z;
        seat.m_groundY = placement.m_y;
        seat.m_seatHeight = isArmrest ? 0.42f : 0.30f; // モデルの座面の高さ（箱の大きさから決めた値）
        seat.m_yaw = placement.m_yaw;
        if (const std::optional<WalkPosition> stand = FindSeatStand(rules, seat); stand.has_value()) {
            seat.m_hasStand = true;
            seat.m_standX = stand->m_x;
            seat.m_standZ = stand->m_z;
        }
        seats.push_back(seat);
    }
    return seats;
}

bool CampLayout::CanSitFrom(const CampSeat& seat, const WalkPosition& position, float forwardX, float forwardZ) {
    const float dx = seat.m_x - position.m_x;
    const float dz = seat.m_z - position.m_z;
    const float distance = std::hypot(dx, dz);
    const float flat = std::hypot(forwardX, forwardZ);
    if (!seat.m_hasStand || distance > kSeatReach || distance < 1e-3f || flat < 1e-3f) {
        return false;
    }
    // 椅子の前は (sin, cos)。椅子から人への向きは (-dx, -dz)
    const bool isInFront = -(std::sin(seat.m_yaw) * dx + std::cos(seat.m_yaw) * dz) / distance >= kSeatFront;
    return isInFront && (forwardX * dx + forwardZ * dz) / (distance * flat) >= kSeatFacing;
}

float CampLayout::ComputeFireHeight(const ValleyWalkRules& rules, const WalkPosition& center) {
    // 石の輪が浮かないように、真ん中と、石の輪の 4 点のうち一番低い地面に置く
    const WalkPosition fire = ComputeFire(center);
    float y = rules.SampleHeight(fire);
    for (const auto& [dx, dz] : { std::pair{ 1.0f, 0.0f }, std::pair{ -1.0f, 0.0f }, std::pair{ 0.0f, 1.0f }, std::pair{ 0.0f, -1.0f } }) {
        y = std::min(y, rules.SampleHeight(WalkPosition{ fire.m_x + dx * kStoneRingRadius, fire.m_z + dz * kStoneRingRadius }));
    }
    return y;
}
