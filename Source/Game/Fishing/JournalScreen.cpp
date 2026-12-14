#include "Game/Fishing/JournalScreen.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "Engine/Scene/Components/UiImage.h"
#include "Engine/Scene/Components/UiText.h"
#include "Engine/Scene/Components/AudioSource.h"
#include "Game/Sounds/GameSounds.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/Day/DayClock.h"
#include "Game/GameActions.h"
#include "Game/Ui/BindingNames.h"

namespace {
    /// @brief カメラの AudioSource（足音と同じ物）で、2D の音を 1 回鳴らす（plan_sounds.md）。
    void PlayOnCamera(Engine::GameObject& camera, const std::shared_ptr<const Engine::SoundClip>& clip, float volume) {
        if (clip == nullptr) {
            return;
        }
        if (Engine::AudioSource* const source = camera.FindComponent<Engine::AudioSource>()) {
            source->PlayOneShot(clip, volume);
        }
    }
} // namespace

namespace {
    /// @brief 手帳の紙の色と字の色（基準の解像度 1280 × 720 の画素で、紙は 1000 × 600）。
    const Engine::Vector4 kPaperColor(0.90f, 0.86f, 0.76f, 0.96f);
    const Engine::Vector4 kInkColor(0.16f, 0.13f, 0.10f, 1.0f);
    constexpr float kPaperWidth = 1000.0f;
    constexpr float kPaperHeight = 600.0f;
    constexpr float kPageFontSize = 21.0f;
    /// @brief 知らせの位置（右上）と字の大きさ。
    constexpr float kNoticeFontSize = 26.0f;

    [[nodiscard]] Engine::UiText& AddText(Engine::GameObject& object, std::shared_ptr<Engine::Font> font, const Engine::Vector2& position, const Engine::Vector2& size, float fontSize,
        Engine::UiTextHorizontalAlignment alignment) {
        Engine::UiText& text = object.AddComponent<Engine::UiText>();
        text.SetAnchors(Engine::Vector2(0.5f, 0.5f), Engine::Vector2(0.5f, 0.5f));
        text.SetPivot(Engine::Vector2(0.5f, 0.5f));
        text.SetAnchoredPosition(position);
        text.SetSizeDelta(size);
        text.SetHorizontalAlignment(alignment);
        text.SetVerticalAlignment(Engine::UiTextVerticalAlignment::Top);
        text.SetWrapEnabled(false);
        text.SetFont(std::move(font));
        text.SetFontSize(fontSize);
        text.SetOrderInLayer(21); // 手帳の紙（20）の上に書く
        return text;
    }

    /// @brief 時刻を「14:05」の形にする。
    [[nodiscard]] std::wstring FormatHour(float hour) {
        const int minutes = static_cast<int>(std::floor(std::clamp(hour, 0.0f, 23.999f) * 60.0f));
        return std::format(L"{}:{:02}", minutes / 60, minutes % 60);
    }
} // namespace

void JournalScreen::Setup(std::shared_ptr<Engine::Font> font, FishingJournal journal, Engine::GameObjectHandle dayClock) {
    m_journal = std::move(journal);
    m_dayClock = dayClock;
    Engine::Scene& scene = GetScene();
    Engine::GameObject& page = scene.CreateObject("JournalPage");
    Engine::UiImage& paper = page.AddComponent<Engine::UiImage>();
    paper.SetColor(kPaperColor);
    paper.SetAnchors(Engine::Vector2(0.5f, 0.5f), Engine::Vector2(0.5f, 0.5f));
    paper.SetPivot(Engine::Vector2(0.5f, 0.5f));
    paper.SetAnchoredPosition(Engine::Vector2(0.0f, 0.0f));
    paper.SetSizeDelta(Engine::Vector2(kPaperWidth, kPaperHeight));
    paper.SetOrderInLayer(20);
    page.SetActive(false);
    m_page = page.GetHandle();
    Engine::GameObject& left = scene.CreateObject("JournalLeft");
    AddText(left, font, Engine::Vector2(-kPaperWidth * 0.25f, 0.0f), Engine::Vector2(kPaperWidth * 0.46f, kPaperHeight - 60.0f), kPageFontSize, Engine::UiTextHorizontalAlignment::Left)
        .SetColor(kInkColor);
    left.SetActive(false);
    m_leftText = left.GetHandle();
    Engine::GameObject& right = scene.CreateObject("JournalRight");
    AddText(right, font, Engine::Vector2(kPaperWidth * 0.25f, 0.0f), Engine::Vector2(kPaperWidth * 0.46f, kPaperHeight - 60.0f), kPageFontSize, Engine::UiTextHorizontalAlignment::Left)
        .SetColor(kInkColor);
    right.SetActive(false);
    m_rightText = right.GetHandle();
    Engine::GameObject& notice = scene.CreateObject("CatchNotice");
    Engine::UiText& noticeText = AddText(notice, std::move(font), Engine::Vector2(330.0f, 300.0f), Engine::Vector2(560.0f, 40.0f), kNoticeFontSize, Engine::UiTextHorizontalAlignment::Right);
    noticeText.SetOutlineColor(Engine::Vector4(0.0f, 0.0f, 0.0f, 0.8f)); // 明るい空の前でも読めるように
    noticeText.SetOutlineWidth(2.0f);
    notice.SetActive(false);
    m_notice = notice.GetHandle();
}

void JournalScreen::OnStart() { m_journalAction = GameActions::Find(GetInputActions(), GameActions::kJournal); }

void JournalScreen::AddCatch(FishKind kind, float sizeCm, float z, float depth, float flowSpeed) {
    FishCatch fishCatch;
    fishCatch.m_kind = kind;
    fishCatch.m_sizeCm = sizeCm;
    fishCatch.m_area = FishingJournal::FindArea(z);
    fishCatch.m_water = FishingJournal::ClassifyWater(depth, flowSpeed);
    if (const Engine::GameObject* const clockObject = GetScene().Resolve(m_dayClock)) {
        if (const DayClock* const clock = clockObject->FindComponent<DayClock>()) {
            fishCatch.m_day = clock->GetDay();
            fishCatch.m_hour = clock->GetHour();
            fishCatch.m_weather = Weather::ClassifyNow(clock->GetWeather(), clock->GetHour());
        }
    }
    const std::optional<FishCatch> bestBefore = m_journal.GetBest(kind);
    const bool isFirst = m_journal.Add(fishCatch);
    const bool isBest = !isFirst && bestBefore.has_value() && sizeCm > bestBefore->m_sizeCm;
    if (Engine::GameObject* const notice = GetScene().Resolve(m_notice)) {
        notice->GetComponent<Engine::UiText>().SetText(std::format(L"{} {:.1f} cm{}", FishSpecies::Get(kind).m_name, sizeCm, isFirst ? L"（はじめて）" : isBest ? L"（いちばん大きい）" : L""));
        notice->SetActive(true);
        m_noticeTime = kNoticeSeconds;
    }
    Refresh();
}

void JournalScreen::ShowNotice(const std::wstring& text) {
    if (Engine::GameObject* const notice = GetScene().Resolve(m_notice)) {
        notice->GetComponent<Engine::UiText>().SetText(text);
        notice->SetActive(true);
        m_noticeTime = kNoticeSeconds;
    }
}

void JournalScreen::AddEaten(FishKind kind) {
    m_journal.AddEaten(kind);
    ShowNotice(std::format(L"{}を食べた", FishSpecies::Get(kind).m_name));
    Refresh();
}

void JournalScreen::Update(float deltaTime) {
    if (GetInputActions().IsPressed(m_journalAction)) {
        m_isOpen = !m_isOpen;
        PlayOnCamera(GetGameObject(), m_sounds != nullptr ? m_sounds->m_pageTurn : nullptr, 0.35f); // 手帳をめくる（23。約 -3 dB。plan_sound_levels.md。前は 0.5）
        Refresh();
    }
    Engine::Scene& scene = GetScene();
    for (const Engine::GameObjectHandle handle : { m_page, m_leftText, m_rightText }) {
        if (Engine::GameObject* const object = scene.Resolve(handle)) {
            object->SetActive(m_isOpen);
        }
    }
    if (m_noticeTime > 0.0f) {
        m_noticeTime -= deltaTime;
        if (m_noticeTime <= 0.0f) {
            if (Engine::GameObject* const notice = scene.Resolve(m_notice)) {
                notice->SetActive(false);
            }
        }
    }
}

void JournalScreen::Close() {
    if (!m_isOpen) {
        return;
    }
    m_isOpen = false; // 字と紙は、次の Update で消す
    PlayOnCamera(GetGameObject(), m_sounds != nullptr ? m_sounds->m_pageTurn : nullptr, 0.35f);
}

void JournalScreen::Refresh() {
    Engine::Scene& scene = GetScene();
    // 左のページ: 釣った魚の記録（新しい順）
    std::wstring left = std::format(L"釣りの手帳　　（{}: 閉じる）\n\n", BindingNames::Primary(GetInputActions(), GameActions::kJournal));
    const std::vector<FishCatch>& catches = m_journal.GetCatches();
    if (catches.empty()) {
        left += L"まだ何も釣っていない。\n川の方を向いて、竿を投げてみよう。";
    }
    for (std::size_t i = 0; i < std::min(catches.size(), kListedCatches); ++i) {
        const FishCatch& fishCatch = catches[catches.size() - 1 - i];
        // 天気は残した記録だけ出す（w6。前の段の記録は 255）
        const std::wstring weather = fishCatch.m_weather < Weather::kNames.size() ? std::wstring(L"　") + Weather::kNames[fishCatch.m_weather] : std::wstring();
        left += std::format(L"{} 日目 {}{}　{}　{:.1f} cm\n　{}\n", fishCatch.m_day, FormatHour(fishCatch.m_hour), weather, FishSpecies::Get(fishCatch.m_kind).m_name,
            fishCatch.m_sizeCm, FishingJournal::FormatPlace(fishCatch.m_area, fishCatch.m_water));
    }
    // 右のページ: 種ごとの一番大きい魚と数（まだの種は名前を伏せる）
    std::wstring right = L"この谷の魚\n\n";
    for (std::size_t i = 0; i < FishSpecies::kCount; ++i) {
        const auto kind = static_cast<FishKind>(i);
        const std::optional<FishCatch> best = m_journal.GetBest(kind);
        if (!best.has_value()) {
            right += L"？？？　（まだ釣っていない）\n\n";
            continue;
        }
        const std::uint32_t eaten = m_journal.GetEaten(kind);
        const std::wstring eatenText = eaten > 0 ? std::format(L"　食べた {} 匹", eaten) : std::wstring();
        right += std::format(L"{}　{} 匹{}\n　いちばん大きい: {:.1f} cm（{}）\n\n", FishSpecies::Get(kind).m_name, m_journal.GetCount(kind), eatenText, best->m_sizeCm,
            FishingJournal::FormatPlace(best->m_area, best->m_water));
    }
    if (Engine::GameObject* const object = scene.Resolve(m_leftText)) {
        object->GetComponent<Engine::UiText>().SetText(std::move(left));
    }
    if (Engine::GameObject* const object = scene.Resolve(m_rightText)) {
        object->GetComponent<Engine::UiText>().SetText(std::move(right));
    }
}
