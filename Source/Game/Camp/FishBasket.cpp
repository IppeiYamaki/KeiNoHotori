#include "Game/Camp/FishBasket.h"

#include <algorithm>
#include <cmath>

bool FishBasket::Add(const KeptFish& fish) {
    if (IsFull()) {
        return false;
    }
    m_fish.push_back(fish);
    return true;
}

void FishBasket::AddForSave(const KeptFish& fish) {
    if (m_fish.size() < kSaveCapacity) {
        m_fish.push_back(fish);
    }
}

std::optional<KeptFish> FishBasket::Take() {
    if (m_fish.empty()) {
        return std::nullopt;
    }
    const KeptFish fish = m_fish.front();
    m_fish.erase(m_fish.begin());
    return fish;
}

Engine::JsonValue FishBasket::ToJson() const {
    Engine::JsonValue list = Engine::JsonValue::MakeArray();
    for (const KeptFish& fish : m_fish) {
        Engine::JsonValue item = Engine::JsonValue::MakeObject();
        item.Set("kind", static_cast<int>(fish.m_kind));
        item.Set("size", static_cast<double>(fish.m_sizeCm));
        list.Add(std::move(item));
    }
    return list;
}

FishBasket FishBasket::FromJson(const Engine::JsonValue& json) {
    FishBasket basket;
    if (!json.IsArray()) {
        return basket;
    }
    for (std::size_t i = 0; i < json.GetSize() && basket.m_fish.size() < kSaveCapacity; ++i) {
        const Engine::JsonValue& item = *json.At(i);
        const int kind = item.GetMemberInt("kind", -1);
        const auto size = static_cast<float>(item.GetMemberNumber("size", 0.0));
        if (kind < 0 || kind >= static_cast<int>(FishSpecies::kCount) || !std::isfinite(size) || size <= 0.0f) {
            continue;
        }
        basket.m_fish.push_back({ static_cast<FishKind>(kind), size });
    }
    return basket;
}
