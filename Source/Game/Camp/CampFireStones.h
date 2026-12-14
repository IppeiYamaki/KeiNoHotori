#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    struct MeshGeometry;
}

/// @brief たき火の石 1 つの置き方（たき火の真ん中の地面から測る）。
struct CampFireStone final {
    std::uint32_t m_variant = 0;  ///< 形の変種（CampFireStones::TryMakeGeometry の番号）
    Engine::Vector3 m_offset;     ///< たき火の真ん中からの位置
    float m_width = 0.0f;         ///< 大きさの倍率（幅 1 m の石に掛ける）
    Engine::Quaternion m_rotation = Engine::Quaternion::Identity();
};

/// @brief たき火の石の輪の、形と置き方（D3D12 にも Scene にも触れない CPU の値。CampFire が描き、TestsG01 が一番外側を測る。計画 plan_camp_chairs.md）。
namespace CampFireStones {
    /// @brief 石の数、置いた位置のずれ（m）、幅の幅（m）、形の変種の数。輪の半径は CampLayout::kStoneRingRadius。
    inline constexpr int kCount = 17;
    inline constexpr float kJitter = 0.018f;  // たき火を全部 6 割にした S4 で、0.03・0.17・0.28 m を 0.6 倍にした
    inline constexpr float kMinWidth = 0.10f;
    inline constexpr float kMaxWidth = 0.17f;
    inline constexpr std::uint32_t kVariantCount = 6;

    /// @brief 変種 1 つの形を作る（手続きの割れた岩。幅 1 m ほど、底が y = 0）。
    /// @param variant 変種の番号（0〜kVariantCount − 1）
    /// @return 作れなければ std::nullopt（Error は TryGenerateRockGeometry が出す）
    [[nodiscard]] std::optional<Engine::MeshGeometry> TryMakeGeometry(std::uint32_t variant);

    /// @brief 石の置き方を決める（いつも同じ並び）。
    [[nodiscard]] std::vector<CampFireStone> ComputePlacements();

    /// @brief 石の点のうち、たき火の真ん中から水平に一番遠い距離（m）。
    /// @return 形を作れなければ std::nullopt
    [[nodiscard]] std::optional<float> TryComputeOuterRadius();
} // namespace CampFireStones
