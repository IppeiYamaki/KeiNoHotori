#include "Game/Items/HandItems.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <string_view>
#include <utility>

#include "Engine/Platform/Window.h"
#include "Engine/Scene/Components/LightComponent.h"
#include "Engine/Scene/Components/UiImage.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/Components/AudioSource.h"
#include "Game/Sounds/GameSounds.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Game/Fishing/FishingRod.h"
#include "Game/Fishing/JournalScreen.h"
#include "Game/GameActions.h"
#include "Game/Player/FirstPersonWalker.h"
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
    /// @brief 懐中電灯の光の色（少し暖かい白）。強さ・届く距離・角度は FlashlightPresets。
    const Engine::Vector3 kFlashlightColor(1.0f, 0.94f, 0.84f);

    /// @brief 環境変数 G01_FLASHLIGHT から、懐中電灯の光の値を選ぶ（手の確かめの間だけの仮の口。無ければ今の値）。
    /// @return 選んだ値
    [[nodiscard]] FlashlightValues ReadFlashlightValues() {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, FlashlightPresets::kVariable) != 0 || value == nullptr) {
            return FlashlightPresets::kCurrent;
        }
        const std::string_view text(value);
        const FlashlightValues values = FlashlightPresets::Choose(text);
        ENGINE_LOG_INFO(std::format("HandItems uses the flashlight values for {}={}: intensity {}, range {} m, outer angle {} rad, inner angle {} rad.",
            FlashlightPresets::kVariable, text, values.m_intensity, values.m_range, values.m_outerAngle, values.m_innerAngle));
        std::free(value);
        return values;
    }
    /// @brief 懐中電灯の持ち位置（カメラの中。右下の手元）。
    const Engine::Vector3 kFlashlightLocal(0.22f, -0.22f, 0.25f);

    /// @brief 画面の真ん中に、正方形の絵を置く。
    [[nodiscard]] Engine::GameObject& CreateCenteredImage(Engine::Scene& scene, const char* name, std::shared_ptr<Engine::Texture> texture, float size, std::uint16_t order) {
        Engine::GameObject& object = scene.CreateObject(name);
        Engine::UiImage& image = object.AddComponent<Engine::UiImage>();
        image.SetTexture(std::move(texture));
        image.SetAnchors(Engine::Vector2(0.5f, 0.5f), Engine::Vector2(0.5f, 0.5f));
        image.SetPivot(Engine::Vector2(0.5f, 0.5f));
        image.SetAnchoredPosition(Engine::Vector2(0.0f, 0.0f));
        image.SetSizeDelta(Engine::Vector2(size, size));
        image.SetOrderInLayer(order);
        object.SetActive(false);
        return object;
    }
} // namespace

void HandItems::Setup(std::shared_ptr<Engine::Texture> baseTexture, std::shared_ptr<Engine::Texture> highlightTexture, HeldItem item) {
    Engine::Scene& scene = GetScene();
    if (baseTexture != nullptr) {
        m_ringBase = CreateCenteredImage(scene, "ItemRingBase", std::move(baseTexture), kRingSize, 10).GetHandle();
    }
    if (highlightTexture != nullptr) {
        m_ringHighlight = CreateCenteredImage(scene, "ItemRingHighlight", std::move(highlightTexture), kRingSize, 11).GetHandle();
    }
    Engine::GameObject& flashlight = scene.CreateObject("Flashlight");
    Engine::LightComponent& light = flashlight.AddComponent<Engine::LightComponent>();
    light.SetType(Engine::LightType::Spot);
    light.SetColor(kFlashlightColor);
    light.SetIntensity(0.0f);
    m_flashlightValues = ReadFlashlightValues();
    light.SetRange(m_flashlightValues.m_range);
    light.SetSpotAngle(m_flashlightValues.m_outerAngle);
    light.SetSpotInnerAngle(m_flashlightValues.m_innerAngle);
    m_flashlight = flashlight.GetHandle();
    m_item = item;
}

void HandItems::OnStart() {
    const Engine::InputActions& actions = GetInputActions();
    m_ringAction = GameActions::Find(actions, GameActions::kItemRing);
    m_castAction = GameActions::Find(actions, GameActions::kCast);
    m_lookAction = GameActions::Find(actions, GameActions::kLook);
    // 始めの持ち物を当てる（竿を持つか、懐中電灯を点けるか）
    const HeldItem start = m_item;
    m_item = HeldItem::Hand;
    const GameSounds* const sounds = std::exchange(m_sounds, nullptr); // 起動の時の持ち替えでは、スイッチの音を鳴らさない
    SetItem(start);
    m_sounds = sounds;
}

bool HandItems::SetItem(HeldItem item) {
    const FirstPersonWalker* const walker = GetGameObject().FindComponent<FirstPersonWalker>();
    if (item == HeldItem::Rod && walker != nullptr && walker->IsSeated()) {
        return false; // 椅子では手と懐中電灯だけ（d3r の問 17。竿はしまう。d7 の問 10）
    }
    FishingRod* const rod = GetGameObject().FindComponent<FishingRod>();
    if (rod != nullptr && rod->IsBlockingWalk()) {
        return false; // 魚が掛かっている間（巻く・眺める・放す）は替えない（問 16）
    }
    if (rod != nullptr) {
        rod->SetHeld(item == HeldItem::Rod); // 竿を離すと、浮きが水にあれば糸を上げる
    }
    const bool wasOn = m_isFlashlightOn;
    if (item == HeldItem::Flashlight && m_item != HeldItem::Flashlight) {
        m_isFlashlightOn = true; // 持つと点く（問 14）
    }
    else if (item != HeldItem::Flashlight) {
        m_isFlashlightOn = false;
    }
    if (wasOn != m_isFlashlightOn && m_sounds != nullptr) {
        PlayOnCamera(GetGameObject(), m_isFlashlightOn ? m_sounds->m_flashlightOn : m_sounds->m_flashlightOff, 0.35f); // 懐中電灯のスイッチ（25。約 -3 dB。plan_sound_levels.md。前は 0.5）
    }
    m_item = item;
    return true;
}

const std::wstring& HandItems::GetGuideText() {
    if (m_isRingOpen) {
        m_guide = std::format(L"マウスを動かして選ぶ（上: 手　右下: 釣り竿　左下: 懐中電灯）　{} を離す: 閉じる", BindingNames::Primary(GetInputActions(), GameActions::kItemRing));
        return m_guide;
    }
    if (!GetServices().GetWindow().IsMouseLocked()) {
        // 見回す案内は出さない（ユーザーの頼み。2026-12-01）。固定する前のクリックはマウスを固定するだけなので、持ち物の案内も出さない
        m_guide.clear();
        return m_guide;
    }
    switch (m_item) {
    case HeldItem::Rod: {
        const FishingRod* const rod = GetGameObject().FindComponent<FishingRod>();
        m_guide = rod != nullptr ? rod->GetGuideText() : L""; // いつも出していた「Tab: 持ち物」は付けない（2026-11-28）
        return m_guide;
    }
    case HeldItem::Flashlight:
        m_guide = std::format(L"{}: 明かりを{}", BindingNames::Click(GetInputActions(), GameActions::kCast), m_isFlashlightOn ? L"消す" : L"点ける");
        return m_guide;
    case HeldItem::Hand:
        break;
    }
    m_guide.clear(); // 手ぶらの時の「Tab: 持ち物を替える」は、いつも出ていたので出さない（2026-11-28）
    return m_guide;
}

void HandItems::Update(float deltaTime) {
    const Engine::InputActions& actions = GetInputActions();
    // 椅子に座ったら竿をしまう（d7 の問 10）
    if (const FirstPersonWalker* const walker = GetGameObject().FindComponent<FirstPersonWalker>(); walker != nullptr && walker->IsSeated() && m_item == HeldItem::Rod) {
        SetItem(HeldItem::Hand);
    }
    const bool isMouseLocked = GetServices().GetWindow().IsMouseLocked();
    const JournalScreen* const journal = GetGameObject().FindComponent<JournalScreen>();
    const bool canUseButtons = isMouseLocked && m_wasMouseLocked && (journal == nullptr || !journal->IsOpen()); // 手帳の間は持ち物を替えない（l2）
    m_wasMouseLocked = isMouseLocked;
    // リング: Tab を押している間だけ出し、向きが区切りに入った時点ですぐ持ち替える（問 12）
    const bool isRingDown = canUseButtons && actions.IsDown(m_ringAction);
    if (isRingDown && !m_isRingOpen) {
        m_ring.Reset();
    }
    m_isRingOpen = isRingDown;
    if (m_isRingOpen) {
        m_ring.AddMotion(actions.GetAxis2D(m_lookAction));
        if (const std::optional<HeldItem> selected = m_ring.GetSelection(); selected.has_value() && *selected != m_item) {
            SetItem(*selected);
        }
    }
    // 懐中電灯を持っている間の左クリックで点け消し（リングの間は受けない）
    if (!m_isRingOpen && canUseButtons && m_item == HeldItem::Flashlight && actions.IsPressed(m_castAction)) {
        m_isFlashlightOn = !m_isFlashlightOn;
        if (m_sounds != nullptr) {
            PlayOnCamera(GetGameObject(), m_isFlashlightOn ? m_sounds->m_flashlightOn : m_sounds->m_flashlightOff, 0.35f); // 懐中電灯のスイッチ（25。約 -3 dB。plan_sound_levels.md。前は 0.5）
        }
    }
    UpdateRingVisual();
    UpdateFlashlight(deltaTime);
}

void HandItems::UpdateRingVisual() {
    Engine::Scene& scene = GetScene();
    if (Engine::GameObject* const base = scene.Resolve(m_ringBase)) {
        base->SetActive(m_isRingOpen);
    }
    if (Engine::GameObject* const highlight = scene.Resolve(m_ringHighlight)) {
        highlight->SetActive(m_isRingOpen);
        if (m_isRingOpen) {
            // 絵の明るい扇は上の区切り。今の持ち物の区切りへ回す（UiImage の回転は左回りが正、区切りの角度は右回り）
            highlight->GetComponent<Engine::UiImage>().SetRotation(-ItemRing::GetSectorAngleDegrees(m_item) * 3.14159265f / 180.0f);
        }
    }
}

void HandItems::SnapFlashlight() {
    Engine::GameObject* const flashlight = GetScene().Resolve(m_flashlight);
    if (flashlight == nullptr) {
        return;
    }
    const Engine::Transform& camera = GetGameObject().GetTransform();
    const Engine::Quaternion cameraRotation = camera.GetWorldRotation();
    Engine::Transform& transform = flashlight->GetTransform();
    transform.SetLocalPosition(camera.GetWorldPosition() + cameraRotation.Rotate(kFlashlightLocal));
    transform.SetLocalRotation(cameraRotation);
}

void HandItems::UpdateFlashlight(float deltaTime) {
    Engine::GameObject* const flashlight = GetScene().Resolve(m_flashlight);
    if (flashlight == nullptr) {
        return;
    }
    const Engine::Transform& camera = GetGameObject().GetTransform();
    const Engine::Quaternion cameraRotation = camera.GetWorldRotation();
    Engine::Transform& transform = flashlight->GetTransform();
    transform.SetLocalPosition(camera.GetWorldPosition() + cameraRotation.Rotate(kFlashlightLocal));
    // 視線に少し遅れて付いてくる
    const float follow = 1.0f - std::exp(-kFlashlightFollowRate * std::max(deltaTime, 0.0f));
    transform.SetLocalRotation(Engine::Slerp(transform.GetLocalRotation(), cameraRotation, follow));
    flashlight->GetComponent<Engine::LightComponent>().SetIntensity(m_item == HeldItem::Flashlight && m_isFlashlightOn ? m_flashlightValues.m_intensity : 0.0f);
}
