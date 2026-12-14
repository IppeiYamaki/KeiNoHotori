#include "Game/Fishing/FishingJournal.h"

#include <algorithm>
#include <cmath>

std::uint8_t FishingJournal::FindArea(float z) {
    std::uint8_t area = 0;
    for (const float border : kAreaBorders) {
        if (z >= border) {
            ++area;
        }
    }
    return area;
}

std::uint8_t FishingJournal::ClassifyWater(float depth, float flowSpeed) {
    if (flowSpeed >= 0.8f) {
        return 1; // 瀬
    }
    return depth >= 0.5f ? 0 : 2; // 淵か浅瀬
}

std::wstring FishingJournal::FormatPlace(std::uint8_t area, std::uint8_t water) {
    return std::wstring(kAreaNames[std::min<std::size_t>(area, kAreaNames.size() - 1)]) + L"の" + kWaterNames[std::min<std::size_t>(water, kWaterNames.size() - 1)];
}

bool FishingJournal::Add(const FishCatch& fishCatch) {
    const auto index = static_cast<std::size_t>(fishCatch.m_kind);
    if (index >= FishSpecies::kCount) {
        return false;
    }
    const bool isFirst = m_counts[index] == 0;
    ++m_counts[index];
    if (!m_best[index].has_value() || fishCatch.m_sizeCm > m_best[index]->m_sizeCm) {
        m_best[index] = fishCatch;
    }
    m_catches.push_back(fishCatch);
    if (m_catches.size() > kMaxCatches) {
        m_catches.erase(m_catches.begin());
    }
    return isFirst;
}

std::optional<FishCatch> FishingJournal::GetBest(FishKind kind) const {
    const auto index = static_cast<std::size_t>(kind);
    return index < FishSpecies::kCount ? m_best[index] : std::nullopt;
}

namespace {
    [[nodiscard]] Engine::JsonValue CatchToJson(const FishCatch& fishCatch) {
        Engine::JsonValue json = Engine::JsonValue::MakeObject();
        json.Set("day", static_cast<int>(fishCatch.m_day));
        json.Set("hour", static_cast<double>(fishCatch.m_hour));
        json.Set("kind", static_cast<int>(fishCatch.m_kind));
        json.Set("size", static_cast<double>(fishCatch.m_sizeCm));
        json.Set("area", static_cast<int>(fishCatch.m_area));
        json.Set("water", static_cast<int>(fishCatch.m_water));
        json.Set("weather", static_cast<int>(fishCatch.m_weather));
        return json;
    }

    [[nodiscard]] std::optional<FishCatch> CatchFromJson(const Engine::JsonValue& json) {
        if (!json.IsObject()) {
            return std::nullopt;
        }
        const int kind = json.GetMemberInt("kind", -1);
        const double size = json.GetMemberNumber("size", -1.0);
        if (kind < 0 || kind >= static_cast<int>(FishSpecies::kCount) || !(size > 0.0) || !std::isfinite(size)) {
            return std::nullopt;
        }
        FishCatch fishCatch;
        fishCatch.m_day = static_cast<std::uint32_t>(std::max(json.GetMemberInt("day", 1), 1));
        fishCatch.m_hour = static_cast<float>(json.GetMemberNumber("hour", 0.0));
        fishCatch.m_kind = static_cast<FishKind>(kind);
        fishCatch.m_sizeCm = static_cast<float>(size);
        fishCatch.m_area = static_cast<std::uint8_t>(std::clamp(json.GetMemberInt("area", 0), 0, static_cast<int>(FishingJournal::kAreaNames.size()) - 1));
        fishCatch.m_water = static_cast<std::uint8_t>(std::clamp(json.GetMemberInt("water", 0), 0, static_cast<int>(FishingJournal::kWaterNames.size()) - 1));
        const int weather = json.GetMemberInt("weather", 255);
        fishCatch.m_weather = weather >= 0 && weather < 3 ? static_cast<std::uint8_t>(weather) : std::uint8_t{ 255 };
        return fishCatch;
    }
} // namespace

Engine::JsonValue FishingJournal::ToJson() const {
    Engine::JsonValue json = Engine::JsonValue::MakeObject();
    Engine::JsonValue catches = Engine::JsonValue::MakeArray();
    for (const FishCatch& fishCatch : m_catches) {
        catches.Add(CatchToJson(fishCatch));
    }
    json.Set("catches", std::move(catches));
    Engine::JsonValue counts = Engine::JsonValue::MakeArray();
    Engine::JsonValue best = Engine::JsonValue::MakeArray();
    Engine::JsonValue eaten = Engine::JsonValue::MakeArray();
    for (std::size_t i = 0; i < FishSpecies::kCount; ++i) {
        counts.Add(static_cast<int>(m_counts[i]));
        eaten.Add(static_cast<int>(m_eaten[i]));
        best.Add(m_best[i].has_value() ? CatchToJson(*m_best[i]) : Engine::JsonValue());
    }
    json.Set("counts", std::move(counts));
    json.Set("best", std::move(best));
    json.Set("eaten", std::move(eaten));
    return json;
}

FishingJournal FishingJournal::FromJson(const Engine::JsonValue& json) {
    FishingJournal journal;
    if (!json.IsObject()) {
        return journal;
    }
    if (const Engine::JsonValue* const catches = json.Find("catches"); catches != nullptr && catches->IsArray()) {
        for (std::size_t i = 0; i < catches->GetSize(); ++i) {
            if (const std::optional<FishCatch> fishCatch = CatchFromJson(*catches->At(i)); fishCatch.has_value()) {
                journal.m_catches.push_back(*fishCatch);
            }
        }
        if (journal.m_catches.size() > kMaxCatches) {
            journal.m_catches.erase(journal.m_catches.begin(), journal.m_catches.end() - static_cast<std::ptrdiff_t>(kMaxCatches));
        }
    }
    const Engine::JsonValue* const counts = json.Find("counts");
    const Engine::JsonValue* const best = json.Find("best");
    const Engine::JsonValue* const eaten = json.Find("eaten");
    for (std::size_t i = 0; i < FishSpecies::kCount; ++i) {
        if (counts != nullptr && counts->IsArray() && i < counts->GetSize()) {
            journal.m_counts[i] = static_cast<std::uint32_t>(std::max(counts->At(i)->GetInt(0), 0));
        }
        if (eaten != nullptr && eaten->IsArray() && i < eaten->GetSize()) {
            journal.m_eaten[i] = static_cast<std::uint32_t>(std::max(eaten->At(i)->GetInt(0), 0));
        }
        if (best != nullptr && best->IsArray() && i < best->GetSize()) {
            journal.m_best[i] = CatchFromJson(*best->At(i));
        }
    }
    return journal;
}
