#include "Game/Camp/CampRest.h"

#include "Game/Camp/FishCooking.h"

#include <cmath>
#include <format>
#include <utility>

#include "Engine/Platform/Window.h"
#include "Engine/Scene/Components/ScreenFade.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/Components/AudioSource.h"
#include "Game/Sounds/GameSounds.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Game/Camp/CampLayout.h"
#include "Game/Day/DayClock.h"
#include "Game/Day/DayCycle.h"
#include "Game/GameActions.h"
#include "Game/Player/FirstPersonWalker.h"
#include "Game/Ui/BindingNames.h"

namespace {
    /// @brief テントと椅子の音の大きさ。
    constexpr float kSoundVolume = 0.42f; // 約 -3 dB（plan_sound_levels.md。ユーザーの言葉「BGMもそうだし全体的に音がでかい」。前は 0.6）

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

void CampRest::Setup(const WalkPosition& campCenter, Engine::GameObjectHandle dayClock, std::vector<CampSeat> seats) {
    m_campCenter = campCenter;
    m_seats = std::move(seats);
    m_dayClock = dayClock;
    Engine::GameObject& fade = GetScene().CreateObject("SleepFade");
    fade.AddComponent<Engine::ScreenFade>();
    m_fade = fade.GetHandle();
}

void CampRest::OnStart() {
    m_interactAction = GameActions::Find(GetInputActions(), GameActions::kInteract);
    m_fastForwardAction = GameActions::Find(GetInputActions(), GameActions::kFastForward);
}

bool CampRest::UpdateSeats() {
    FirstPersonWalker* const walker = GetGameObject().FindComponent<FirstPersonWalker>();
    Engine::GameObject* const clockObject = GetScene().Resolve(m_dayClock);
    DayClock* const clock = clockObject != nullptr ? clockObject->FindComponent<DayClock>() : nullptr;
    if (walker == nullptr) {
        return false;
    }
    const Engine::InputActions& actions = GetInputActions();
    const bool canUseButtons = GetServices().GetWindow().IsMouseLocked();
    if (walker->IsSeated()) {
        // 座っている間: Space を押している間だけ早送り（問 9）、E で立つ（問 8。歩くキーで立つのは FirstPersonWalker）
        const bool isFast = canUseButtons && actions.IsDown(m_fastForwardAction);
        if (clock != nullptr) {
            clock->SetSpeedScale(isFast ? kFastForwardScale : 1.0f);
        }
        if (canUseButtons && actions.IsPressed(m_interactAction) && walker->StandUp()) {
            PlayOnCamera(GetGameObject(), m_sounds != nullptr ? m_sounds->m_chairCreak : nullptr, kSoundVolume * 0.6f); // 椅子のきしみ（22）
        }
        // 案内のキーは、今の割り当てから作る（G01a ⑤）
        const std::wstring fastKey = BindingNames::Primary(actions, GameActions::kFastForward);
        const std::wstring interactKey = BindingNames::Primary(actions, GameActions::kInteract);
        m_guide = isFast ? std::format(L"時を早く進めている…（{} を離す: 止める）　{}: 立つ", fastKey, interactKey)
                         : std::format(L"{} 長押し: 時を早く進める　{} か {}: 立つ", fastKey, interactKey, BindingNames::Move(actions));
        return true;
    }
    if (clock != nullptr) {
        clock->SetSpeedScale(1.0f);
    }
    // たき火で焼く・食べるができる時は、そちらを先にする（E がぶつからないように。たき火で魚を焼く段）
    if (const FishCooking* const cooking = GetGameObject().FindComponent<FishCooking>(); cooking != nullptr && (cooking->WantsInteract() || cooking->HasInteractedThisFrame())) {
        return false;
    }
    // 立つ動きが終わるまでは、座り直さない
    if (!walker->CanSitOnSeat()) {
        return false;
    }
    // 椅子の前で、椅子の方を向いているか
    const Engine::Transform& camera = GetGameObject().GetTransform();
    const Engine::Vector3 position = camera.GetWorldPosition();
    const Engine::Vector3 forward = camera.GetWorldRotation().Rotate(Engine::Vector3::Forward());
    for (const CampSeat& seat : m_seats) {
        if (!CampLayout::CanSitFrom(seat, WalkPosition{ position.x, position.z }, forward.x, forward.z)) {
            continue;
        }
        m_guide = std::format(L"{}: 椅子に座る", BindingNames::Primary(actions, GameActions::kInteract));
        m_guideAnchor = Engine::Vector3(seat.m_x, seat.m_groundY + seat.m_seatHeight + kChairGuideHeight, seat.m_z); // 字は椅子の上（S5b）
        if (canUseButtons && actions.IsPressed(m_interactAction)) {
            walker->SitOnSeat(Engine::Vector3(seat.m_x, seat.m_groundY + seat.m_seatHeight + CampLayout::kSeatEyeHeight, seat.m_z), seat.m_yaw,
                WalkPosition{ seat.m_standX, seat.m_standZ });
            PlayOnCamera(GetGameObject(), m_sounds != nullptr ? m_sounds->m_chairCreak : nullptr, kSoundVolume); // 椅子のきしみ（22）
        }
        return true;
    }
    return false;
}

void CampRest::Update(float deltaTime) {
    Engine::Scene& scene = GetScene();
    Engine::GameObject* const clockObject = scene.Resolve(m_dayClock);
    DayClock* const clock = clockObject != nullptr ? clockObject->FindComponent<DayClock>() : nullptr;
    Engine::GameObject* const fadeObject = scene.Resolve(m_fade);
    Engine::ScreenFade* const fade = fadeObject != nullptr ? fadeObject->FindComponent<Engine::ScreenFade>() : nullptr;
    m_phaseTime += deltaTime;
    m_guideAnchor.reset();
    switch (m_phase) {
    case Phase::FadingOut:
        if (m_phaseTime >= kFadeOutSeconds) {
            WakeUp();
            m_phase = Phase::Dark;
            m_phaseTime = 0.0f;
        }
        m_guide.clear();
        return;
    case Phase::Dark:
        if (m_phaseTime >= kDarkSeconds) {
            if (fade != nullptr) {
                fade->StartFadeIn(kFadeInSeconds);
            }
            m_phase = Phase::FadingIn;
            m_phaseTime = 0.0f;
        }
        return;
    case Phase::FadingIn:
        if (m_phaseTime >= kFadeInSeconds) {
            m_phase = Phase::Awake;
        }
        return;
    case Phase::Awake:
        break;
    }
    // 椅子（d7）
    if (UpdateSeats()) {
        return;
    }
    // テントの入口の前か
    const Engine::Vector3 position = GetGameObject().GetTransform().GetWorldPosition();
    const WalkPosition entrance = CampLayout::ComputeTentEntrance(m_campCenter);
    const bool isNearTent = std::hypot(position.x - entrance.m_x, position.z - entrance.m_z) <= kSleepReach;
    if (!isNearTent || clock == nullptr) {
        m_guide.clear();
        return;
    }
    // 字はテントの入口の前の上（S5b。地面の高さは、立った目の高さから出す）
    m_guideAnchor = Engine::Vector3(entrance.m_x, position.y - FirstPersonWalker::kStandEyeHeight + kTentGuideHeight, entrance.m_z);
    if (!DayCycle::CanSleep(clock->GetHour())) {
        m_guide = L"テント: まだ明るい（夕方 17 時から眠れる）";
        return;
    }
    m_guide = std::format(L"{}: テントで眠る（次の朝まで）", BindingNames::Primary(GetInputActions(), GameActions::kInteract));
    if (GetServices().GetWindow().IsMouseLocked() && GetInputActions().IsPressed(m_interactAction)) {
        if (fade != nullptr) {
            fade->StartFadeOut(kFadeOutSeconds);
        }
        PlayOnCamera(GetGameObject(), m_sounds != nullptr ? m_sounds->m_tentZipper : nullptr, kSoundVolume); // テントのファスナー（21）
        m_phase = Phase::FadingOut;
        m_phaseTime = 0.0f;
        m_guide.clear();
    }
}

void CampRest::StopFastForward() {
    if (Engine::GameObject* const clockObject = GetScene().Resolve(m_dayClock)) {
        if (DayClock* const clock = clockObject->FindComponent<DayClock>()) {
            clock->SetSpeedScale(1.0f);
        }
    }
    m_guide.clear(); // 案内は次の Update で今の所から作り直す
}

void CampRest::WakeUp() {
    Engine::Scene& scene = GetScene();
    if (Engine::GameObject* const clockObject = scene.Resolve(m_dayClock)) {
        if (DayClock* const clock = clockObject->FindComponent<DayClock>()) {
            // 日が替わる前（夕方〜夜 0 時）に眠ったら次の日へ。0 時を過ぎていれば、日はもう替わっている
            if (clock->GetHour() >= DayCycle::kSleepStartHour) {
                clock->AdvanceDay();
            }
            clock->SetHour(DayCycle::kWakeHour);
        }
    }
    if (FirstPersonWalker* const walker = GetGameObject().FindComponent<FirstPersonWalker>()) {
        walker->Teleport(CampLayout::ComputeTentEntrance(m_campCenter), CampLayout::kFacingYaw, 0.0f);
    }
    if (m_onSlept) {
        m_onSlept();
    }
}
