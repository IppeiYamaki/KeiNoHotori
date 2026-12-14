#include "Game/Camp/FishCooking.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Platform/Window.h"
#include "Engine/Scene/Components/AudioSource.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/Fishing/JournalScreen.h"
#include "Game/GameActions.h"
#include "Game/Player/FirstPersonWalker.h"
#include "Game/Sounds/GameSounds.h"
#include "Game/Ui/BindingNames.h"

namespace {
    /// @brief 串を立てる所の、たき火の真ん中からの距離（m。石の輪の外）と、立てる向き（度。串の番号の順）と、地面からの傾き（度）と長さ（m）と太さ（m）。
    constexpr float kSkewerDistance = 0.95f;
    constexpr float kSkewerAngles[FishCooking::kMaxSkewers] = { 40.0f, 160.0f, 280.0f };
    constexpr float kSkewerTiltDegrees = 65.0f;
    constexpr float kSkewerLength = 0.8f;
    constexpr float kSkewerRadius = 0.012f;
    /// @brief 魚を刺す所（串の根元からの長さ。m。炎の外で、尖った先が魚の口から出る高さ）。
    constexpr float kFishAlongSkewer = 0.45f;
    /// @brief 串の魚を、釣った大きさより大きく見せる倍率（手の確かめの指摘 12「魚が小さくて棒に埋もれてしまい、わからなかった」）。
    constexpr float kCookingFishScale = 1.6f;
    /// @brief 串の色（皮をむいた枝）と、焼けた魚の色（濃い茶）と、焼けた魚の色を混ぜる割合。
    const Engine::Vector4 kStickColor(0.40f, 0.30f, 0.20f, 1.0f);
    const Engine::Vector4 kCookedColor(0.32f, 0.20f, 0.10f, 1.0f);
    constexpr float kCookedBlend = 0.7f;
    /// @brief 串を立てた時の、じゅっという音の大きさ。
    constexpr float kSizzleVolume = 0.25f; // 約 -3 dB（plan_sound_levels.md。ユーザーの言葉「BGMもそうだし全体的に音がでかい」。前は 0.35）
    constexpr float kPi = 3.14159265f;
} // namespace

void FishCooking::Setup(const Engine::Vector3& fireCenter, std::array<Engine::Model, FishSpecies::kCount> fishModels, std::shared_ptr<Engine::Mesh> stickMesh,
    std::shared_ptr<Engine::Shader> shader, FishBasket basket) {
    m_fireCenter = fireCenter;
    m_fishModels = std::move(fishModels);
    m_stickMesh = std::move(stickMesh);
    m_shader = std::move(shader);
    m_basket = std::move(basket);
}

void FishCooking::OnStart() { m_interactAction = GameActions::Find(GetInputActions(), GameActions::kInteract); }

FishBasket FishCooking::GetBasketForSave() const {
    FishBasket basket = m_basket;
    for (const Skewer& skewer : m_skewers) {
        basket.AddForSave(skewer.m_fish); // 串の途中の魚は、かごに戻す（かごの上限を超えても残す。焼け具合は残さない）
    }
    return basket;
}

bool FishCooking::IsAtFire() const {
    const Engine::Transform& camera = GetGameObject().GetTransform();
    const Engine::Vector3 eye = camera.GetWorldPosition();
    const float dx = m_fireCenter.x - eye.x;
    const float dz = m_fireCenter.z - eye.z;
    const float distance = std::hypot(dx, dz);
    if (distance > kCookReach || distance < 1.0e-3f) {
        return false;
    }
    const Engine::Vector3 forward = camera.GetWorldRotation().Rotate(Engine::Vector3::Forward());
    const float flat = std::hypot(forward.x, forward.z);
    return flat > 1.0e-3f && (forward.x * dx + forward.z * dz) / (flat * distance) >= kFacingDot;
}

bool FishCooking::WantsInteract() const {
    if (!IsAtFire()) {
        return false;
    }
    const bool hasDone = std::any_of(m_skewers.begin(), m_skewers.end(), [](const Skewer& s) { return FishCookingRule::ComputeDoneness(s.m_seconds) >= 1.0f; });
    const bool canPlace = !m_basket.GetFish().empty() && m_skewers.size() < kMaxSkewers;
    return hasDone || canPlace;
}

void FishCooking::Update(float deltaTime) {
    m_hasInteractedThisFrame = false;
    // 焼く: 時間で焼け、焼けるほど色を濃くする
    for (Skewer& skewer : m_skewers) {
        skewer.m_seconds += std::max(deltaTime, 0.0f);
        const float done = FishCookingRule::ComputeDoneness(skewer.m_seconds) * kCookedBlend;
        for (std::size_t i = 0; i < skewer.m_materials.size(); ++i) {
            const Engine::Vector4& raw = skewer.m_baseColors[i];
            skewer.m_materials[i]->SetBaseColor(Engine::Vector4(raw.x + (kCookedColor.x * raw.x - raw.x) * done, raw.y + (kCookedColor.y * raw.y - raw.y) * done,
                raw.z + (kCookedColor.z * raw.z - raw.z) * done, raw.w));
        }
    }
    m_guide.clear();
    const FirstPersonWalker* const walker = GetGameObject().FindComponent<FirstPersonWalker>();
    const JournalScreen* const journal = GetGameObject().FindComponent<JournalScreen>();
    if ((walker != nullptr && walker->IsSeated()) || (journal != nullptr && journal->IsOpen()) || !WantsInteract()) {
        return;
    }
    const auto done = std::find_if(m_skewers.begin(), m_skewers.end(), [](const Skewer& s) { return FishCookingRule::ComputeDoneness(s.m_seconds) >= 1.0f; });
    const bool canUseButtons = GetServices().GetWindow().IsMouseLocked();
    if (done != m_skewers.end()) {
        m_guide = std::format(L"{}: 焼けた{}を食べる", BindingNames::Primary(GetInputActions(), GameActions::kInteract), FishSpecies::Get(done->m_fish.m_kind).m_name);
        if (canUseButtons && GetInputActions().IsPressed(m_interactAction)) {
            EatDoneSkewer();
            m_hasInteractedThisFrame = true;
        }
        return;
    }
    m_guide = std::format(L"{}: 魚を串に刺して焼く（かごに {} 匹）", BindingNames::Primary(GetInputActions(), GameActions::kInteract), m_basket.GetFish().size());
    if (canUseButtons && GetInputActions().IsPressed(m_interactAction)) {
        if (const std::optional<KeptFish> fish = m_basket.Take(); fish.has_value()) {
            PlaceSkewer(*fish);
            m_hasInteractedThisFrame = true;
        }
    }
}

void FishCooking::PlaceSkewer(const KeptFish& fish) {
    // 空いている所を探す
    std::size_t slot = 0;
    while (slot < kMaxSkewers && std::any_of(m_skewers.begin(), m_skewers.end(), [slot](const Skewer& s) { return s.m_slot == slot; })) {
        ++slot;
    }
    if (slot >= kMaxSkewers) {
        static_cast<void>(m_basket.Add(fish));
        return;
    }
    Engine::Scene& scene = GetScene();
    const float angle = kSkewerAngles[slot] * kPi / 180.0f;
    const Engine::Vector3 outward(std::sin(angle), 0.0f, std::cos(angle));
    const Engine::Vector3 base = m_fireCenter + outward * kSkewerDistance;
    // 串は、たき火の方へ傾けて地面に刺す
    const float tilt = kSkewerTiltDegrees * kPi / 180.0f;
    const Engine::Vector3 direction = outward * -std::cos(tilt) + Engine::Vector3(0.0f, std::sin(tilt), 0.0f);
    Skewer skewer;
    skewer.m_fish = fish;
    skewer.m_slot = slot;
    // 串（円柱は真ん中が原点で Y の向き）
    Engine::GameObject& stick = scene.CreateObject("CookingSkewer");
    Engine::Transform& stickTransform = stick.GetTransform();
    stickTransform.SetLocalPosition(base + direction * (kSkewerLength * 0.5f));
    stickTransform.SetLocalRotation(Engine::Quaternion::FromTo(Engine::Vector3::Up(), direction));
    stickTransform.SetLocalScale(Engine::Vector3(kSkewerRadius * 2.0f, kSkewerLength, kSkewerRadius * 2.0f));
    auto stickMaterial = std::make_shared<Engine::Material>(m_shader, kStickColor);
    stickMaterial->SetMetallic(0.0f);
    stickMaterial->SetRoughness(0.9f);
    Engine::MeshRenderer& stickRenderer = stick.AddComponent<Engine::MeshRenderer>();
    stickRenderer.SetMesh(m_stickMesh);
    stickRenderer.SetMaterials({ stickMaterial });
    skewer.m_stick = stick.GetHandle();
    // 魚（モデルの長い向きは X。串の向きに合わせ、大きさを釣った魚に合わせる。材質はこの魚だけの写しにして、焼けるほど暗くする）
    const Engine::Model& model = m_fishModels[static_cast<std::size_t>(fish.m_kind)];
    if (model.m_mesh != nullptr) {
        Engine::GameObject& fishObject = scene.CreateObject("CookingFish");
        Engine::Transform& fishTransform = fishObject.GetTransform();
        fishTransform.SetLocalPosition(base + direction * kFishAlongSkewer);
        // 魚の長い向き（X）を串に沿わせ、横腹（Z）を輪の周りの向きにする（たき火の周りから魚の横腹が見える。背は火の外の側）
        const Engine::Vector3 around(outward.z, 0.0f, -outward.x);
        const Engine::Vector3 back = outward * std::sin(tilt) + Engine::Vector3(0.0f, std::cos(tilt), 0.0f);
        fishTransform.SetLocalRotation(Engine::Quaternion::LookRotation(around, back));
        const float scale = kCookingFishScale * fish.m_sizeCm * 0.01f / FishSpecies::Get(fish.m_kind).m_modelLength;
        fishTransform.SetLocalScale(Engine::Vector3(scale, scale, scale));
        for (const std::shared_ptr<Engine::Material>& material : model.m_materials) {
            auto copy = std::make_shared<Engine::Material>(*material);
            skewer.m_baseColors.push_back(copy->GetBaseColor());
            skewer.m_materials.push_back(copy);
        }
        Engine::MeshRenderer& renderer = fishObject.AddComponent<Engine::MeshRenderer>();
        renderer.SetMesh(model.m_mesh);
        renderer.SetMaterials(skewer.m_materials);
        skewer.m_fishObject = fishObject.GetHandle();
    }
    // じゅっという音（雨のたき火の音を小さく 1 回）
    if (m_sounds != nullptr && m_sounds->m_fireSizzle != nullptr) {
        if (Engine::AudioSource* const source = GetGameObject().FindComponent<Engine::AudioSource>()) {
            source->PlayOneShot(m_sounds->m_fireSizzle, kSizzleVolume);
        }
    }
    m_skewers.push_back(std::move(skewer));
}

void FishCooking::PlaceForShot(const KeptFish& fish, float cookedSeconds) {
    PlaceSkewer(fish);
    if (!m_skewers.empty()) {
        m_skewers.back().m_seconds = cookedSeconds;
    }
}

void FishCooking::EatDoneSkewer() {
    const auto done = std::find_if(m_skewers.begin(), m_skewers.end(), [](const Skewer& s) { return FishCookingRule::ComputeDoneness(s.m_seconds) >= 1.0f; });
    if (done == m_skewers.end()) {
        return;
    }
    Engine::Scene& scene = GetScene();
    scene.Destroy(done->m_stick);
    scene.Destroy(done->m_fishObject);
    if (JournalScreen* const journal = GetGameObject().FindComponent<JournalScreen>()) {
        journal->AddEaten(done->m_fish.m_kind);
    }
    m_skewers.erase(done);
}
