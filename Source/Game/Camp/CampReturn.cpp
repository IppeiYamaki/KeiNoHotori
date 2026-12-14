#include "Game/Camp/CampReturn.h"

#include <chrono>
#include <format>
#include <string>
#include <utility>

#include "Engine/Platform/Time.h"
#include "Engine/Scene/Components/ScreenFade.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Logger.h"
#include "Game/Camp/CampRest.h"
#include "Game/Fishing/FishingRod.h"
#include "Game/Items/HandItems.h"
#include "Game/Player/FirstPersonWalker.h"
#include "Game/River/ValleyTrails.h"
#include "Game/Ui/OptionsPause.h"

namespace {
    /// @brief 戻る時の ScreenFade を引く（無ければ nullptr）。
    Engine::ScreenFade* FindFade(Engine::Scene& scene, Engine::GameObjectHandle handle) {
        Engine::GameObject* const object = scene.Resolve(handle);
        return object != nullptr ? object->FindComponent<Engine::ScreenFade>() : nullptr;
    }
} // namespace

void CampReturn::Setup(const WalkPosition& campCenter, const std::vector<CampSeat>& seats, const ValleyTrails* trails) {
    m_trails = trails;
    std::vector<CampReturnMark> marks = trails != nullptr ? CampReturnRules::MakeMarks(*trails, campCenter) : std::vector<CampReturnMark>{};
    if (marks.empty()) {
        ENGINE_LOG_WARN("CampReturn has no trail marks. Returning to the camp will not be available.");
    }
    m_search.Reset(CampReturnRules::MakeCandidates(campCenter, seats), std::move(marks));
    m_searchMilliseconds = 0.0;
    m_searchFrames = 0;
    if (m_fadeObject == Engine::GameObjectHandle{}) {
        Engine::GameObject& fade = GetScene().CreateObject("CampReturnFade");
        fade.AddComponent<Engine::ScreenFade>(); // 初めは透明（眠りの SleepFade と同じ形で、別の物を使う）
        m_fadeObject = fade.GetHandle();
    }
}

bool CampReturn::Begin(OptionsPause& pause) {
    if (GetRefusal() != CampReturnRefusal::None || !pause.BeginReturning()) {
        return false;
    }
    m_fade.Begin();
    m_pause = &pause;
    if (Engine::ScreenFade* const fade = FindFade(GetScene(), m_fadeObject)) {
        fade->StartFadeOut(CampReturnFade::kFadeOutSeconds);
    }
    ENGINE_LOG_INFO("CampReturn started returning to the camp.");
    return true;
}

void CampReturn::OnDestroy() {
    // 戻る途中で場面が下りる時（× や Alt+F4）: 手順をやめる。時の倍率は OptionsMenu::OnDestroy の ForceClose が戻し、暗い画面は場面と一緒に消える
    if (m_fade.IsActive()) {
        m_fade.Cancel();
        if (m_pause != nullptr) {
            m_pause->EndReturning();
        }
    }
    m_pause = nullptr;
}

void CampReturn::UpdateFade() {
    Engine::ScreenFade* const fade = FindFade(GetScene(), m_fadeObject);
    // 真っ黒になるまで待つ（ScreenFade は止めた時の中でも進む）
    if (m_fade.IsFadingOut() && fade != nullptr && fade->IsFading()) {
        return;
    }
    switch (m_fade.Advance(Engine::Time::GetUnscaledDeltaTime())) {
    case CampReturnFadeEvent::Relocate:
        static_cast<void>(MoveToCamp()); // 移せなければ Warn を残し、そのまま明るくする（何も変えない）
        break;
    case CampReturnFadeEvent::StartFadeIn:
        if (fade != nullptr) {
            fade->StartFadeIn(CampReturnFade::kFadeInSeconds);
        }
        break;
    case CampReturnFadeEvent::Finish:
        // 印は下ろさない（OptionsMenu が IsReturning が false になったのを見て、印を下ろすのと閉じて時を戻すのを 1 度に行う。
        // ここで先に下ろすと、OptionsMenu が戻り終えたのに気づかず、板を消したまま開きっぱなしになる。R2 の手の確かめの不具合）
        m_pause = nullptr;
        ENGINE_LOG_INFO("CampReturn finished returning to the camp.");
        break;
    case CampReturnFadeEvent::None:
        break;
    }
}

void CampReturn::Update([[maybe_unused]] float deltaTime) {
    if (m_fade.IsActive()) {
        UpdateFade();
        return;
    }
    if (m_search.IsDone() || m_trails == nullptr) {
        return;
    }
    const FirstPersonWalker* const walker = GetGameObject().FindComponent<FirstPersonWalker>();
    const ValleyWalkRules* const rules = walker != nullptr ? walker->GetRules() : nullptr;
    if (rules == nullptr) {
        return;
    }
    // 1 フレームに 1 つだけ進める（目印 1 つへの歩きは最大 1,200 コマ。時を止めている間も進める）
    const auto begin = std::chrono::steady_clock::now();
    const bool isDone = m_search.StepOne(*rules, *m_trails);
    m_searchMilliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
    ++m_searchFrames;
    if (isDone) {
        LogResults();
    }
}

CampReturnRefusal CampReturn::GetRefusal() const {
    const FishingRod* const rod = GetGameObject().FindComponent<FishingRod>();
    const CampRest* const rest = GetGameObject().FindComponent<CampRest>();
    CampReturnState state;
    state.m_isBusy = m_isBusy || m_fade.IsActive();
    state.m_isSleeping = rest != nullptr && rest->IsSleeping();
    state.m_isFishHooked = rod != nullptr && rod->IsBlockingWalk();
    state.m_isSearching = m_trails != nullptr && !m_search.IsDone();
    state.m_hasPlace = m_search.IsDone() && m_search.HasUsable();
    return CampReturnRules::Decide(state);
}

bool CampReturn::RelocateNow() {
    if (GetRefusal() != CampReturnRefusal::None) {
        return false;
    }
    return MoveToCamp();
}

bool CampReturn::MoveToCamp() {
    FirstPersonWalker* const walker = GetGameObject().FindComponent<FirstPersonWalker>();
    const ValleyWalkRules* const rules = walker != nullptr ? walker->GetRules() : nullptr;
    const std::optional<WalkPosition> place = rules != nullptr ? m_search.ChoosePlace(*rules) : std::nullopt;
    if (!place.has_value()) {
        ENGINE_LOG_WARN("CampReturn found no place to stand at the camp now. The player was not moved.");
        return false;
    }
    // 先に場所を決めてから、糸・早送り・歩き・明かりの順にそろえる（どれも読み直さず、今の値を残す）
    if (FishingRod* const rod = GetGameObject().FindComponent<FishingRod>()) {
        static_cast<void>(rod->CancelUnhookedLine()); // 魚が掛かっていないのは GetRefusal で見た（暗くする間は時が止まっていて変わらない）
    }
    if (CampRest* const rest = GetGameObject().FindComponent<CampRest>()) {
        rest->StopFastForward();
    }
    walker->Relocate(*place, CampLayout::kFacingYaw, CampReturnRules::kPitch);
    if (HandItems* const items = GetGameObject().FindComponent<HandItems>()) {
        items->SnapFlashlight(); // カメラは Relocate で動いた後
    }
    ENGINE_LOG_INFO(std::format("CampReturn moved the player to the camp at ({:.2f}, {:.2f}).", place->m_x, place->m_z));
    return true;
}

void CampReturn::LogResults() const {
    std::string text = std::format("CampReturn checked {} places in {:.1f} ms over {} frames:", m_search.GetResults().size(), m_searchMilliseconds, m_searchFrames);
    for (const CampReturnCandidate& candidate : m_search.GetResults()) {
        text += std::format(" ({:.2f}, {:.2f}) stand={} mark={} steps={};", candidate.m_position.m_x, candidate.m_position.m_z, candidate.m_canStand,
            candidate.m_reachedMark.has_value() ? static_cast<int>(*candidate.m_reachedMark) : -1, candidate.m_frames);
    }
    if (m_search.HasUsable()) {
        ENGINE_LOG_INFO(text);
    }
    else {
        ENGINE_LOG_WARN(text + " No place can be used, so returning to the camp will not be available.");
    }
}
