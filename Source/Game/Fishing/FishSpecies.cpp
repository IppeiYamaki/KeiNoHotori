#include "Game/Fishing/FishSpecies.h"

#include <algorithm>
#include <cmath>

namespace {
    /// @brief 種の表（FishKind の順）。
    constexpr std::array<FishSpeciesInfo, FishSpecies::kCount> kSpecies = { {
        { L"ニッコウイワナ", "Models/Iwana/Iwana.glb", 0.182f, 15.0f, 35.0f },
        { L"ヤマメ", "Models/Fish/Yamame.glb", 0.145f, 12.0f, 28.0f },
        { L"カワムツ", "Models/Fish/Kawamutsu.glb", 0.168f, 10.0f, 18.0f },
        { L"タカハヤ", "Models/Fish/Takahaya.glb", 0.094f, 6.0f, 12.0f },
    } };

    /// @brief 0〜1 のなめらかな段（edge0 から edge1 へ 0 から 1）。
    [[nodiscard]] float Ramp(float edge0, float edge1, float x) {
        const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
} // namespace

const FishSpeciesInfo& FishSpecies::Get(FishKind kind) { return kSpecies[std::min(static_cast<std::size_t>(kind), kCount - 1)]; }

std::array<float, FishSpecies::kCount> FishSpecies::ComputeWeights(const FishSpot& spot) {
    const float deep = Ramp(0.3f, 0.9f, spot.m_depth);
    const float shallow = 1.0f - Ramp(0.15f, 0.5f, spot.m_depth);
    const float slow = 1.0f - Ramp(0.2f, 0.8f, spot.m_flowSpeed);
    const float moving = Ramp(0.2f, 0.6f, spot.m_flowSpeed) * (1.0f - Ramp(1.2f, 2.0f, spot.m_flowSpeed));
    const float upstream = std::clamp(spot.m_upstream, 0.0f, 1.0f);
    std::array<float, kCount> weights{};
    weights[static_cast<std::size_t>(FishKind::Iwana)] = 0.05f + deep * (0.3f + 1.2f * upstream);
    weights[static_cast<std::size_t>(FishKind::Yamame)] = 0.05f + moving * (0.4f + 0.6f * deep) * (0.6f + 0.4f * upstream);
    weights[static_cast<std::size_t>(FishKind::Kawamutsu)] = 0.05f + slow * (0.3f + 0.7f * deep) * (1.3f - upstream);
    weights[static_cast<std::size_t>(FishKind::Takahaya)] = 0.05f + shallow * 1.2f;
    return weights;
}

FishKind FishSpecies::Choose(const FishSpot& spot, float random) {
    const std::array<float, kCount> weights = ComputeWeights(spot);
    float total = 0.0f;
    for (const float weight : weights) {
        total += weight;
    }
    float pick = std::clamp(random, 0.0f, 0.999999f) * total;
    for (std::size_t i = 0; i < kCount; ++i) {
        if (pick < weights[i]) {
            return static_cast<FishKind>(i);
        }
        pick -= weights[i];
    }
    return FishKind::Takahaya;
}

float FishSpecies::ChooseSizeCm(FishKind kind, float random) {
    const FishSpeciesInfo& info = Get(kind);
    const float t = std::clamp(random, 0.0f, 1.0f);
    // 小さい方が多い（2 乗で寄せる）。0.5 cm に丸める
    const float size = info.m_minSizeCm + (info.m_maxSizeCm - info.m_minSizeCm) * t * t;
    return std::round(size * 2.0f) / 2.0f;
}
