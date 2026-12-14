#include "Game/Day/GameSave.h"

#include <algorithm>
#include <cmath>

Engine::JsonValue GameSave::ToJson(const GameSaveData& data) {
    Engine::JsonValue json = Engine::JsonValue::MakeObject();
    json.Set("day", static_cast<int>(data.m_day));
    json.Set("hour", static_cast<double>(data.m_hour));
    json.Set("hasPosition", data.m_hasPosition);
    json.Set("x", static_cast<double>(data.m_x));
    json.Set("z", static_cast<double>(data.m_z));
    json.Set("yaw", static_cast<double>(data.m_yaw));
    json.Set("item", static_cast<int>(data.m_item));
    json.Set("journal", data.m_journal.ToJson());
    json.Set("basket", data.m_basket.ToJson());
    return json;
}

std::optional<GameSaveData> GameSave::FromJson(const Engine::JsonValue& json) {
    if (!json.IsObject()) {
        return std::nullopt;
    }
    GameSaveData data;
    data.m_day = static_cast<std::uint32_t>(std::max(json.GetMemberInt("day", 1), 1));
    data.m_hour = static_cast<float>(json.GetMemberNumber("hour", DayCycle::kStartHour));
    data.m_hasPosition = json.GetMemberBool("hasPosition", false);
    data.m_x = static_cast<float>(json.GetMemberNumber("x", 0.0));
    data.m_z = static_cast<float>(json.GetMemberNumber("z", 0.0));
    data.m_yaw = static_cast<float>(json.GetMemberNumber("yaw", 0.0));
    const int item = json.GetMemberInt("item", 0);
    data.m_item = item == static_cast<int>(HeldItem::Rod) ? HeldItem::Rod : item == static_cast<int>(HeldItem::Flashlight) ? HeldItem::Flashlight : HeldItem::Hand;
    if (const Engine::JsonValue* const journal = json.Find("journal"); journal != nullptr) {
        data.m_journal = FishingJournal::FromJson(*journal);
    }
    if (const Engine::JsonValue* const basket = json.Find("basket"); basket != nullptr) {
        data.m_basket = FishBasket::FromJson(*basket);
    }
    if (!std::isfinite(data.m_hour) || !std::isfinite(data.m_x) || !std::isfinite(data.m_z) || !std::isfinite(data.m_yaw)) {
        return std::nullopt;
    }
    data.m_hour = DayCycle::WrapHour(data.m_hour);
    return data;
}
