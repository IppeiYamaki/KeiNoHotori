#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "Engine/Utility/Json.h"
#include "Game/Fishing/FishSpecies.h"

/// @brief 持ち帰った魚 1 匹（計画 plan_cook.md の c1）。
struct KeptFish final {
    FishKind m_kind = FishKind::Iwana;
    float m_sizeCm = 0.0f; ///< 大きさ（cm）
};

/// @brief 持ち帰った魚のかご（D3D12 にも Scene にも触れない CPU の値。セーブに残す。c1・c5）。
class FishBasket final {
public:
    /// @brief かごに入る数（問 1）。
    static constexpr std::size_t kCapacity = 3;
    /// @brief セーブに残せる数（かごと、串に刺している途中の魚。串は 3 本まで）。
    static constexpr std::size_t kSaveCapacity = kCapacity + 3;

    /// @brief 入れる（いっぱいなら false）。
    bool Add(const KeptFish& fish);
    /// @brief セーブの時に、串の途中の魚をかごに戻す（kCapacity を超えても kSaveCapacity まで入れる。超えている間は Add が断る）。
    void AddForSave(const KeptFish& fish);
    /// @brief 一番先に入れた魚を出す（空なら std::nullopt）。
    [[nodiscard]] std::optional<KeptFish> Take();
    [[nodiscard]] bool IsFull() const { return m_fish.size() >= kCapacity; }
    [[nodiscard]] const std::vector<KeptFish>& GetFish() const { return m_fish; }

    /// @brief JSON にする・読む（読めない物は飛ばし、kSaveCapacity を超える分は捨てる）。
    [[nodiscard]] Engine::JsonValue ToJson() const;
    [[nodiscard]] static FishBasket FromJson(const Engine::JsonValue& json);

private:
    std::vector<KeptFish> m_fish;
};

/// @brief 串の魚の焼け方（c3。問 2・問 4）。
namespace FishCookingRule {
    /// @brief 焼けるまでの秒（実の秒）。
    inline constexpr float kCookSeconds = 90.0f;
    /// @brief 焼けた度合い（0〜1。焼き過ぎは無い）。
    [[nodiscard]] inline float ComputeDoneness(float seconds) {
        const float t = seconds / kCookSeconds;
        return t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    }
} // namespace FishCookingRule
