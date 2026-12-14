#include "Game/Fishing/FishingRod.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <random>
#include <utility>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshPrimitives.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Scene/Components/AudioSource.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/Camp/FishCooking.h"
#include "Game/Day/DayClock.h"
#include "Game/Fishing/FishingTuning.h"
#include "Game/Fishing/JournalScreen.h"
#include "Game/GameActions.h"
#include "Game/River/RiverWaterSimulation.h"
#include "Game/Sounds/GameSounds.h"
#include "Game/Ui/BindingNames.h"

// RiverWaterSimulation.h から Windows の PlaySound の置き換えが入るので、竿の PlaySound の名前と重ならないように外す
#ifdef PlaySound
#undef PlaySound
#endif

namespace {
    /// @brief 水の音（浮き・つつき・当たり・放す）の 3D の距離（m。段 f）。
    constexpr float kWaterSoundMinDistance = 2.0f;
    constexpr float kWaterSoundMaxDistance = 40.0f;
    /// @brief 竿の根元の位置（カメラの中。右下）。
    constexpr Engine::Vector3 kRodBase(0.28f, -0.32f, 0.45f);
    /// @brief 竿の長さと根元の太さの半径（m。先は形で 0.22 倍に細くなる）。
    constexpr float kRodLength = 1.8f;
    constexpr float kRodRadius = 0.009f;
    /// @brief ふだんの竿の傾き（カメラの中の向き）と、溜め切ったときの傾き（後ろへ引く）。
    constexpr Engine::Vector3 kRodRestDirection(0.10f, 0.62f, 0.78f);
    constexpr Engine::Vector3 kRodChargedDirection(0.12f, 0.96f, -0.25f);
    /// @brief 糸の太さの半径（m）と、浮きの胴の半径と長さの半分（m）と、頭の半径（m）。
    constexpr float kLineRadius = 0.0012f;
    constexpr float kFloatRadius = 0.016f;
    constexpr float kFloatHalfLength = 0.03f;
    constexpr float kFloatTopRadius = 0.012f;
    /// @brief 色（竿は濃い焦げ茶の漆、糸は半ば透ける白、浮きの胴は白、頭は赤）と、竿のつや。
    constexpr Engine::Vector4 kRodColor(0.10f, 0.055f, 0.03f, 1.0f);
    constexpr float kRodRoughness = 0.3f;
    constexpr Engine::Vector4 kLineColor(0.82f, 0.84f, 0.80f, 1.0f);
    constexpr Engine::Vector4 kFloatColor(0.92f, 0.91f, 0.86f, 1.0f);
    constexpr Engine::Vector4 kFloatTopColor(0.90f, 0.16f, 0.08f, 1.0f);
    /// @brief 波紋の色と、広がる秒と、着水・つつき・本当たり・放すの広がり（m）。
    constexpr Engine::Vector4 kRippleColor(0.85f, 0.90f, 0.92f, 0.55f);
    constexpr float kRippleSeconds = 1.4f;
    constexpr float kRipplePlopSize = 0.45f;
    constexpr float kRippleNibbleSize = 0.18f;
    constexpr float kRippleBiteSize = 0.6f;
    /// @brief 魚が掛かっている間の竿の傾き（前へ引かれる。e4）と、揺れの大きさと速さ。
    constexpr Engine::Vector3 kRodPulledDirection(0.05f, 0.42f, 0.91f);
    constexpr float kRodShakeAmount = 0.035f;
    constexpr float kRodShakeRate = 23.0f;
    /// @brief つつきの浮きの揺れ（m）と、本当たりで沈む深さ（m）。
    constexpr float kNibbleBob = 0.018f;
    constexpr float kBiteSink = 0.07f;
    /// @brief リールの音の大きさと、巻いている間に魚が跳ねる音の間（秒。plan_sounds.md の 19・20）。
    constexpr float kReelVolume = 0.5f;
    /// @brief リールを巻く音を鳴らすか（手の確かめの指摘 10「リールの音が微妙なので一旦外して」で false。音を作り直したら true に戻す）。
    constexpr bool kUseReelSound = false;
    constexpr float kSplashIntervalMin = 0.9f;
    constexpr float kSplashIntervalMax = 2.0f;
    /// @brief 巻き終わる所（カメラの中。足元の少し前）。
    constexpr Engine::Vector3 kReelEndLocal(0.15f, -1.3f, 1.2f);
    /// @brief 眺める魚の位置（カメラの中。目の前 0.4 m）と、始めの回り（少し斜めから見る）。
    constexpr Engine::Vector3 kFishHandLocal(0.0f, -0.06f, 0.4f);
    constexpr float kFishStartYaw = 0.35f;
    constexpr float kFishStartPitch = 0.0f;
    /// @brief 眺める魚をマウスで回す感度（1 画素あたりのラジアン）と、上下の限界。
    constexpr float kFishTurnSensitivity = 0.006f;
    constexpr float kFishMaxPitch = 1.2f;
    /// @brief 放した魚の弧の高さ（m）。
    constexpr float kReleaseArcHeight = 0.6f;

    /// @brief 円柱の形の物を、from から to へ渡す位置・向き・大きさにする（親の無い物）。
    void PlaceCylinder(Engine::Transform& transform, const Engine::Vector3& from, const Engine::Vector3& to, float radius) {
        const Engine::Vector3 delta = to - from;
        const float length = delta.Length();
        transform.SetLocalPosition((from + to) * 0.5f);
        if (length > 1e-5f) {
            transform.SetLocalRotation(Engine::Quaternion::FromTo(Engine::Vector3::Up(), delta / length));
        }
        transform.SetLocalScale(Engine::Vector3(radius, length, radius));
    }

    /// @brief 形と色を持つ物を作る。
    [[nodiscard]] Engine::GameObject& CreateVisual(Engine::Scene& scene, const char* name, const std::shared_ptr<Engine::Mesh>& mesh, const std::shared_ptr<Engine::Shader>& shader,
        const Engine::Vector4& color, float roughness = 0.6f) {
        Engine::GameObject& object = scene.CreateObject(name);
        Engine::MeshRenderer& renderer = object.AddComponent<Engine::MeshRenderer>();
        renderer.SetMesh(mesh);
        auto material = std::make_shared<Engine::Material>(shader, color);
        material->SetMetallic(0.0f);
        material->SetRoughness(roughness);
        renderer.SetMaterial(std::move(material));
        return object;
    }

    /// @brief 先へ細くなる管（竿）の形。高さ 1、根元の半径 1、先の半径 kTipRatio。Y が軸で、原点が真ん中。
    [[nodiscard]] std::shared_ptr<Engine::Mesh> CreateTaperedTube(Engine::GraphicsDevice& device) {
        constexpr std::uint32_t kSides = 10;
        constexpr std::uint32_t kRings = 8;
        constexpr float kTipRatio = 0.22f;
        std::vector<Engine::VertexPositionNormalTexture> vertices;
        std::vector<std::uint32_t> indices;
        for (std::uint32_t ring = 0; ring <= kRings; ++ring) {
            const float t = static_cast<float>(ring) / static_cast<float>(kRings);
            const float radius = 1.0f + (kTipRatio - 1.0f) * t;
            for (std::uint32_t side = 0; side <= kSides; ++side) {
                const float angle = 6.28318530718f * static_cast<float>(side) / static_cast<float>(kSides);
                Engine::VertexPositionNormalTexture vertex;
                vertex.m_position = Engine::Vector3(std::cos(angle) * radius, t - 0.5f, std::sin(angle) * radius);
                vertex.m_normal = Engine::Vector3(std::cos(angle), 0.0f, std::sin(angle));
                vertex.m_texCoord = Engine::Vector2(static_cast<float>(side) / static_cast<float>(kSides), t);
                vertices.push_back(vertex);
            }
        }
        for (std::uint32_t ring = 0; ring < kRings; ++ring) {
            for (std::uint32_t side = 0; side < kSides; ++side) {
                const std::uint32_t a = ring * (kSides + 1) + side;
                const std::uint32_t b = a + kSides + 1;
                indices.insert(indices.end(), { a, a + 1, b, a + 1, b + 1, b });
            }
        }
        auto mesh = std::make_shared<Engine::Mesh>();
        return mesh->Create(device, vertices, indices) ? mesh : nullptr;
    }

    /// @brief 先の尖った枝（魚を焼く串）の形。高さ 1、根元の半径 1。Y が軸で、原点が真ん中。
    /// @note  根元から少しずつ細くなり、節のような小さなふくらみがあり、上の端の kPointLength は削った先のように尖る（手の確かめの指摘 11）。
    [[nodiscard]] std::shared_ptr<Engine::Mesh> CreateSharpStick(Engine::GraphicsDevice& device) {
        constexpr std::uint32_t kSides = 8;
        constexpr std::uint32_t kRings = 16;
        constexpr float kPointLength = 0.12f; // 尖らせる長さ（高さの割合）
        constexpr float kShaftTipRatio = 0.75f;
        constexpr float kPointRatio = 0.05f;
        std::vector<Engine::VertexPositionNormalTexture> vertices;
        std::vector<std::uint32_t> indices;
        for (std::uint32_t ring = 0; ring <= kRings; ++ring) {
            const float t = static_cast<float>(ring) / static_cast<float>(kRings);
            const float shaftEnd = 1.0f - kPointLength;
            float radius = 0.0f;
            if (t <= shaftEnd) {
                const float u = t / shaftEnd;
                radius = (1.0f + (kShaftTipRatio - 1.0f) * u) * (1.0f + 0.07f * std::sin(u * 19.0f)); // 節のふくらみ
            }
            else {
                const float u = (t - shaftEnd) / kPointLength;
                radius = kShaftTipRatio + (kPointRatio - kShaftTipRatio) * u;
            }
            for (std::uint32_t side = 0; side <= kSides; ++side) {
                const float angle = 6.28318530718f * static_cast<float>(side) / static_cast<float>(kSides);
                Engine::VertexPositionNormalTexture vertex;
                vertex.m_position = Engine::Vector3(std::cos(angle) * radius, t - 0.5f, std::sin(angle) * radius);
                vertex.m_normal = Engine::Vector3(std::cos(angle), 0.0f, std::sin(angle));
                vertex.m_texCoord = Engine::Vector2(static_cast<float>(side) / static_cast<float>(kSides), t);
                vertices.push_back(vertex);
            }
        }
        for (std::uint32_t ring = 0; ring < kRings; ++ring) {
            for (std::uint32_t side = 0; side < kSides; ++side) {
                const std::uint32_t a = ring * (kSides + 1) + side;
                const std::uint32_t b = a + kSides + 1;
                indices.insert(indices.end(), { a, a + 1, b, a + 1, b + 1, b });
            }
        }
        auto mesh = std::make_shared<Engine::Mesh>();
        return mesh->Create(device, vertices, indices) ? mesh : nullptr;
    }
} // namespace

std::shared_ptr<FishingVisuals> CreateFishingVisuals(Engine::GraphicsDevice& device, std::shared_ptr<Engine::Shader> shader) {
    auto visuals = std::make_shared<FishingVisuals>();
    visuals->m_cylinder = Engine::CreateCylinderMesh(device, 1.0f, 1.0f);
    visuals->m_sphere = Engine::CreateSphereMesh(device, 1.0f);
    visuals->m_rod = CreateTaperedTube(device);
    visuals->m_sharpStick = CreateSharpStick(device);
    visuals->m_floatBody = Engine::CreateCapsuleMesh(device, 1.0f, 2.0f);
    visuals->m_ring = Engine::CreateTorusMesh(device, 1.0f, 0.04f);
    visuals->m_shader = std::move(shader);
    return visuals;
}

void FishingRod::Setup(const ValleyData& data, const FishingVisuals& visuals, std::array<Engine::Model, FishSpecies::kCount> fishes, const GameSounds* sounds,
    const FishingTuning* tuning, Engine::GameObjectHandle water) {
    m_valleyCountZ = ValleyData::kSampleCountZ;
    m_fishRandom ^= std::random_device{}();
    m_flow.emplace(data);
    m_waterObject = water;
    m_bite = FishingBite(std::random_device{}());
    m_sounds = sounds;
    m_tuning = tuning;
    ApplyTuning();
    Engine::Scene& scene = GetScene();
    Engine::GameObject& rod = CreateVisual(scene, "FishingRodModel", visuals.m_rod != nullptr ? visuals.m_rod : visuals.m_cylinder, visuals.m_shader, kRodColor, kRodRoughness);
    rod.GetTransform().SetParent(&GetGameObject().GetTransform(), false);
    // 竿の音（投げる「ひゅっ」）は 2D で、竿に付ける。水の音は、鳴らす前に動かす 3D の所から鳴らす（浮きは隠れている間があるので、浮きに付けない）
    rod.AddComponent<Engine::AudioSource>();
    Engine::GameObject& waterSound = scene.CreateObject("FishingWaterSound");
    Engine::AudioSource& waterSource = waterSound.AddComponent<Engine::AudioSource>();
    waterSource.SetSpatial(true);
    waterSource.SetDistanceRange(kWaterSoundMinDistance, kWaterSoundMaxDistance);
    m_waterSoundObject = waterSound.GetHandle();
    // リールを巻く音（ループ。始めは音量 0。plan_sounds.md の 19）。手の確かめの指摘 10 で一旦外す（kUseReelSound を true にすると戻る）
    if (kUseReelSound && m_sounds != nullptr && m_sounds->m_reelLoop != nullptr) {
        Engine::GameObject& reelSound = scene.CreateObject("FishingReelSound");
        reelSound.GetTransform().SetParent(&GetGameObject().GetTransform(), false);
        Engine::AudioSource& reelSource = reelSound.AddComponent<Engine::AudioSource>();
        reelSource.SetClip(m_sounds->m_reelLoop);
        reelSource.SetLooping(true);
        reelSource.SetVolume(0.0f);
        reelSource.SetPlayOnStart(true);
        m_reelSoundObject = reelSound.GetHandle();
    }
    Engine::GameObject& line = CreateVisual(scene, "FishingLine", visuals.m_cylinder, visuals.m_shader, kLineColor);
    // 浮き: 白い胴（縦長のカプセル）と、上に赤い頭。頭は胴の子
    Engine::GameObject& floatObject = CreateVisual(scene, "FishingFloat", visuals.m_floatBody != nullptr ? visuals.m_floatBody : visuals.m_sphere, visuals.m_shader, kFloatColor, 0.4f);
    floatObject.GetTransform().SetLocalScale(Engine::Vector3(kFloatRadius, kFloatHalfLength * 0.5f, kFloatRadius));
    Engine::GameObject& floatTop = CreateVisual(scene, "FishingFloatTop", visuals.m_sphere, visuals.m_shader, kFloatTopColor, 0.35f);
    floatTop.SetActive(false);
    m_floatTopObject = floatTop.GetHandle();
    line.SetActive(false);
    floatObject.SetActive(false);
    // 波紋の輪（混ぜて描く。アルファを下げて消す）
    if (visuals.m_ring != nullptr) {
        Engine::GameObject& ripple = CreateVisual(scene, "FishingRipple", visuals.m_ring, visuals.m_shader, kRippleColor, 0.1f);
        Engine::MeshRenderer& renderer = ripple.GetComponent<Engine::MeshRenderer>();
        m_rippleMaterial = renderer.GetMaterials().empty() ? nullptr : renderer.GetMaterials()[0];
        if (m_rippleMaterial != nullptr) {
            m_rippleMaterial->SetAlphaMode(Engine::AlphaMode::Blend);
        }
        ripple.SetActive(false);
        m_rippleObject = ripple.GetHandle();
    }
    m_rodObject = rod.GetHandle();
    m_lineObject = line.GetHandle();
    m_floatObject = floatObject.GetHandle();
    for (std::size_t i = 0; i < fishes.size(); ++i) {
        if (fishes[i].m_mesh == nullptr) {
            continue;
        }
        Engine::GameObject& fishObject = scene.CreateObject("FishingFish");
        Engine::MeshRenderer& renderer = fishObject.AddComponent<Engine::MeshRenderer>();
        renderer.SetMesh(std::move(fishes[i].m_mesh));
        renderer.SetMaterials(std::move(fishes[i].m_materials));
        fishObject.SetActive(false);
        m_fishObjects[i] = fishObject.GetHandle();
    }
}

void FishingRod::OnStart() {
    const Engine::InputActions& actions = GetInputActions();
    m_castAction = GameActions::Find(actions, GameActions::kCast);
    m_keepAction = GameActions::Find(actions, GameActions::kInteract);
    m_retrieveAction = GameActions::Find(actions, GameActions::kRetrieve);
    m_lookAction = GameActions::Find(actions, GameActions::kLook);
    UpdateVisuals();
}

void FishingRod::Update(float deltaTime) {
    if (!m_flow.has_value()) {
        return;
    }
    m_time += deltaTime;
    if (!m_isHeld) {
        m_wasMouseLocked = GetServices().GetWindow().IsMouseLocked();
        UpdateRipple(deltaTime);
        return; // 竿を持っていない間は、投げも当たりも進めない（竿と糸と浮きは SetHeld で隠してある）
    }
    // 浮きを流す流れの元: 浅い水の計算の今の水（読み戻せていなければ焼いた流れ。釣りを戻す段の問 1）
    const Engine::GameObject* const water = GetScene().Resolve(m_waterObject);
    const RiverWaterSimulation* const simulation = water != nullptr ? water->FindComponent<RiverWaterSimulation>() : nullptr;
    m_flow->SetLiveWater(simulation != nullptr ? simulation->GetLiveWater() : nullptr);
    const bool isMouseLocked = GetServices().GetWindow().IsMouseLocked();
    const JournalScreen* const journalScreen = GetGameObject().FindComponent<JournalScreen>();
    const bool canUseButtons = isMouseLocked && m_wasMouseLocked && (journalScreen == nullptr || !journalScreen->IsOpen());
    m_wasMouseLocked = isMouseLocked;
    ApplyTuning();
    // 魚が掛かっている間は、投げる・上げるの操作を受けず、浮きも流さない
    if (!m_bite.IsFishHooked()) {
        const FishingPhase beforeInput = m_cast.GetPhase();
        UpdateInput(canUseButtons);
        // 撮りの道具（CastForShot）: 溜めを決まった時間だけ進めて、向いている方へ投げる
        if (m_hasShotCast && m_cast.GetPhase() == FishingPhase::Idle) {
            m_hasShotCast = false;
            const Engine::Transform& camera = GetGameObject().GetTransform();
            const Engine::Vector3 forward = camera.GetWorldRotation().Rotate(Engine::Vector3::Forward());
            const Engine::Vector3 origin = camera.GetWorldPosition();
            m_cast.BeginCharge();
            constexpr float kShotChargeStep = 0.05f;
            for (float charged = 0.0f; charged < m_shotCharge * FishingCast::kChargeSeconds; charged += kShotChargeStep) {
                m_cast.Update(*m_flow, origin.x, origin.z, kShotChargeStep);
            }
            m_cast.Release(*m_flow, origin.x, origin.y, origin.z, forward.x, forward.z);
        }
        if (beforeInput == FishingPhase::Charging && m_cast.GetPhase() == FishingPhase::Flying && m_sounds != nullptr) {
            PlaySound(m_sounds->m_castWhoosh, false, Engine::Vector3::Zero());
        }
        const FishingPhase beforeUpdate = m_cast.GetPhase();
        const Engine::Vector3 anchor = GetGameObject().GetTransform().GetWorldPosition();
        m_cast.Update(*m_flow, anchor.x, anchor.z, deltaTime);
        if (beforeUpdate == FishingPhase::Flying && m_cast.GetPhase() == FishingPhase::Drifting && m_sounds != nullptr) {
            PlaySound(m_sounds->m_floatPlop, true, Engine::Vector3(m_cast.GetFloatX(), m_cast.GetFloatY(), m_cast.GetFloatZ()));
        }
        if (beforeUpdate == FishingPhase::Flying && m_cast.GetPhase() == FishingPhase::Drifting) {
            StartRipple(Engine::Vector3(m_cast.GetFloatX(), m_cast.GetFloatY(), m_cast.GetFloatZ()), kRipplePlopSize);
        }
    }
    UpdateBite(deltaTime, canUseButtons);
    UpdateVisuals();
    UpdateRipple(deltaTime);
}

void FishingRod::CastForShot(float charge) {
    m_hasShotCast = true;
    m_shotCharge = std::clamp(charge, 0.0f, 1.0f);
}

void FishingRod::SetHeld(bool isHeld) {
    if (m_isHeld == isHeld) {
        return;
    }
    m_isHeld = isHeld;
    if (!isHeld) {
        m_cast.CancelCharge();
        m_cast.Retrieve(); // 浮きが水にあれば、糸を上げて手元へ戻す
    }
    UpdateVisuals();
}

bool FishingRod::CancelUnhookedLine() {
    if (m_bite.IsFishHooked()) {
        return false; // 魚や手帳を消さない（巻く・眺める・放すを終えてから）
    }
    m_cast.CancelCharge();
    m_cast.Retrieve();
    m_bite.Reset(); // つつき・本当たりも、時の進む次の更新を待たずに直す
    m_rippleTime = -1.0f;
    if (Engine::GameObject* const ripple = GetScene().Resolve(m_rippleObject)) {
        ripple->SetActive(false);
    }
    if (Engine::GameObject* const reel = GetScene().Resolve(m_reelSoundObject)) {
        reel->GetComponent<Engine::AudioSource>().SetVolume(0.0f);
    }
    UpdateVisuals();
    return true;
}

std::wstring FishingRod::GetGuideText() const {
    if (!GetServices().GetWindow().IsMouseLocked()) {
        return L"クリック: 竿を持つ"; // マウスの固定（CaptureMouse。替えない）
    }
    // 押す所は「左クリック」、押し続ける・離す所は「左ボタン」（キーに替えれば、どちらもキーの字。G01a ⑤ の Q1 の A）
    const Engine::InputActions& actions = GetInputActions();
    switch (m_bite.GetPhase()) {
    case BitePhase::Nibble:
        return std::format(L"つついている…まだ待つ（今は合わせない）　{}: 糸を上げる", BindingNames::Click(actions, GameActions::kRetrieve));
    case BitePhase::Bite:
        return std::format(L"浮きが沈んだ！ 今すぐ {}: 合わせる", BindingNames::Click(actions, GameActions::kCast));
    case BitePhase::Reeling:
        return std::format(L"{}を押している間: 巻く", BindingNames::Primary(actions, GameActions::kCast));
    case BitePhase::Viewing:
        return std::format(L"マウス: 魚を回して眺める　{}: 放す　{}: 持ち帰る", BindingNames::Click(actions, GameActions::kCast),
            BindingNames::Primary(actions, GameActions::kInteract));
    case BitePhase::Releasing:
        return L"魚を川へ帰した";
    case BitePhase::Waiting:
        break;
    }
    switch (m_cast.GetPhase()) {
    case FishingPhase::Charging:
        return std::format(L"{}を離す: 投げる（長く押すほど遠くへ）", BindingNames::Primary(actions, GameActions::kCast));
    case FishingPhase::Flying:
        return L"…";
    case FishingPhase::Drifting:
        return std::format(L"浮きを見て待つ（沈んだら合わせる）　{}: 糸を上げる", BindingNames::Click(actions, GameActions::kRetrieve));
    case FishingPhase::Idle:
        break;
    }
    return std::format(L"川の方を向いて {}を長押し: 溜める", BindingNames::Primary(actions, GameActions::kCast));
}

void FishingRod::StartRipple(const Engine::Vector3& position, float size) {
    Engine::GameObject* const ripple = GetScene().Resolve(m_rippleObject);
    if (ripple == nullptr) {
        return;
    }
    ripple->GetTransform().SetLocalPosition(position + Engine::Vector3(0.0f, 0.004f, 0.0f));
    ripple->SetActive(true);
    m_rippleTime = 0.0f;
    m_rippleSize = size;
    UpdateRipple(0.0f);
}

void FishingRod::UpdateRipple(float deltaTime) {
    Engine::GameObject* const ripple = GetScene().Resolve(m_rippleObject);
    if (ripple == nullptr || m_rippleTime < 0.0f) {
        return;
    }
    m_rippleTime += deltaTime;
    const float t = m_rippleTime / kRippleSeconds;
    if (t >= 1.0f) {
        ripple->SetActive(false);
        m_rippleTime = -1.0f;
        return;
    }
    // 速く広がり始めて遅くなる。輪は平たくし、広がるほど薄くする
    const float radius = m_rippleSize * (1.0f - (1.0f - t) * (1.0f - t)) + 0.02f;
    ripple->GetTransform().SetLocalScale(Engine::Vector3(radius, 0.15f, radius));
    if (m_rippleMaterial != nullptr) {
        Engine::Vector4 color = kRippleColor;
        color.w *= (1.0f - t) * (1.0f - t);
        m_rippleMaterial->SetBaseColor(color);
    }
}

void FishingRod::UpdateInput(bool canUseButtons) {
    const Engine::InputActions& actions = GetInputActions();
    if (!GetServices().GetWindow().IsMouseLocked()) {
        m_cast.CancelCharge(); // マウスを離したら、溜めをやめる（浮きは流れたまま）
        return;
    }
    if (!canUseButtons) {
        return;
    }
    if (actions.IsPressed(m_retrieveAction)) {
        m_cast.CancelCharge();
        m_cast.Retrieve();
        return;
    }
    if (actions.IsPressed(m_castAction)) {
        m_cast.BeginCharge();
    }
    if (m_cast.GetPhase() == FishingPhase::Charging && actions.IsReleased(m_castAction)) {
        const Engine::Transform& camera = GetGameObject().GetTransform();
        const Engine::Vector3 forward = camera.GetWorldRotation().Rotate(Engine::Vector3::Forward());
        const Engine::Vector3 origin = camera.GetWorldPosition();
        m_cast.Release(*m_flow, origin.x, origin.y, origin.z, forward.x, forward.z);
    }
}

void FishingRod::UpdateBite(float deltaTime, bool canUseButtons) {
    const Engine::InputActions& actions = GetInputActions();
    BiteInput input;
    input.m_deltaTime = deltaTime;
    input.m_isFloatInWater = m_cast.GetPhase() == FishingPhase::Drifting;
    if (input.m_isFloatInWater) {
        const RiverFlowSample sample = m_flow->Sample(m_cast.GetFloatX(), m_cast.GetFloatZ());
        input.m_depth = sample.m_depth;
        input.m_flowSpeed = std::hypot(sample.m_flowX, sample.m_flowZ);
    }
    input.m_isHookPressed = canUseButtons && actions.IsPressed(m_castAction);
    input.m_isReelDown = canUseButtons && actions.IsDown(m_castAction);
    // 天気: 曇りと雨の間は、よく掛かる（w6。問 4 の A）
    if (const Engine::GameObject* const clockObject = GetScene().Resolve(m_dayClock)) {
        if (const DayClock* const clock = clockObject->FindComponent<DayClock>()) {
            input.m_weatherScale = Weather::ComputeBiteIntervalScale(clock->GetWeather(), clock->GetHour());
        }
    }
    // 眺める間に E で持ち帰る（かごがいっぱいなら知らせる。たき火で魚を焼く段の c1）
    if (m_bite.GetPhase() == BitePhase::Viewing && canUseButtons && actions.IsPressed(m_keepAction)) {
        FishCooking* const cooking = GetGameObject().FindComponent<FishCooking>();
        JournalScreen* const journal = GetGameObject().FindComponent<JournalScreen>();
        if (cooking == nullptr) {
            // たき火が無い場面（たき火の形を作れなかった時）は、持ち帰れない。知らせも出さない
        }
        else if (cooking->GetBasket().Add({ m_fishKind, m_fishSizeCm })) {
            static_cast<void>(m_bite.Keep());
            m_cast.Retrieve(); // 持ち帰ったら、浮きを手元へ戻して Idle へ（放す時と同じ。Keep の終わりの印は、すぐ後の Update が消すので、ここで戻す）
            if (journal != nullptr) {
                journal->ShowNotice(std::format(L"{}をかごに入れた（{} / {}）", FishSpecies::Get(m_fishKind).m_name, cooking->GetBasket().GetFish().size(), FishBasket::kCapacity));
            }
        }
        else if (journal != nullptr) {
            journal->ShowNotice(std::format(L"かごがいっぱい（{} 匹まで）", FishBasket::kCapacity));
        }
    }
    const BitePhase before = m_bite.GetPhase();
    m_bite.Update(input);
    const BitePhase after = m_bite.GetPhase();
    const Engine::Vector3 floatPosition(m_cast.GetFloatX(), m_cast.GetFloatY(), m_cast.GetFloatZ());
    // 巻いている間: リールの音を鳴らし、ときどき魚が跳ねる水音を鳴らす（plan_sounds.md の 19・20）
    const float fishingVolume = std::clamp(m_tuning != nullptr ? m_tuning->m_fishingVolume : FishingTuning{}.m_fishingVolume, 0.0f, 1.0f);
    if (Engine::GameObject* const reel = GetScene().Resolve(m_reelSoundObject)) {
        const bool isReeling = after == BitePhase::Reeling && input.m_isReelDown;
        reel->GetComponent<Engine::AudioSource>().SetVolume(isReeling ? kReelVolume * fishingVolume : 0.0f);
    }
    if (after == BitePhase::Reeling && m_sounds != nullptr) {
        m_splashTimer -= std::max(deltaTime, 0.0f);
        if (m_splashTimer <= 0.0f) {
            m_fishRandom = m_fishRandom * 1664525u + 1013904223u;
            const std::uint32_t pick = m_fishRandom >> 16;
            PlaySound(m_sounds->m_fishSplash[pick % m_sounds->m_fishSplash.size()], true, m_hookPosition);
            m_splashTimer = kSplashIntervalMin + (kSplashIntervalMax - kSplashIntervalMin) * static_cast<float>(pick & 0xFFu) / 255.0f;
        }
    }
    else {
        m_splashTimer = kSplashIntervalMin;
    }
    if (before == BitePhase::Bite && after == BitePhase::Reeling) {
        m_hookPosition = floatPosition;
        // 掛かった魚の種と大きさを、浮きの所の水で決める（l1）
        const RiverFlowSample sample = m_flow->Sample(floatPosition.x, floatPosition.z);
        FishSpot spot;
        spot.m_depth = sample.m_depth;
        spot.m_flowSpeed = std::hypot(sample.m_flowX, sample.m_flowZ);
        spot.m_upstream = floatPosition.z / (static_cast<float>(std::max(m_valleyCountZ, 2u) - 1) * ValleyData::kCellSize);
        const auto next = [this] {
            m_fishRandom = m_fishRandom * 1664525u + 1013904223u;
            return static_cast<float>(m_fishRandom >> 8) / static_cast<float>(1u << 24);
        };
        m_fishKind = FishSpecies::Choose(spot, next());
        m_fishSizeCm = FishSpecies::ChooseSizeCm(m_fishKind, next());
    }
    // つつきの「こつ」と本当たりの「ぽちゃ」（e4）を、浮きの所で鳴らす
    if (m_sounds != nullptr && before != after) {
        if (after == BitePhase::Nibble) {
            PlaySound(m_sounds->m_nibbleTick, true, floatPosition);
        }
        else if (after == BitePhase::Bite) {
            PlaySound(m_sounds->m_bitePlop, true, floatPosition);
        }
    }
    if (before != after && (after == BitePhase::Nibble || after == BitePhase::Bite)) {
        StartRipple(floatPosition, after == BitePhase::Bite ? kRippleBiteSize : kRippleNibbleSize);
    }
    if (before == BitePhase::Reeling && after == BitePhase::Viewing) {
        m_fishYaw = kFishStartYaw;
        m_fishPitch = kFishStartPitch;
        // 釣りの手帳に残し、知らせを出す（l2）
        if (JournalScreen* const journal = GetGameObject().FindComponent<JournalScreen>()) {
            const RiverFlowSample sample = m_flow->Sample(m_hookPosition.x, m_hookPosition.z);
            journal->AddCatch(m_fishKind, m_fishSizeCm, m_hookPosition.z, sample.m_depth, std::hypot(sample.m_flowX, sample.m_flowZ));
        }
    }
    // 眺める間は、マウスで魚を回す（見回しは FirstPersonWalker が止める）
    if (after == BitePhase::Viewing && GetServices().GetWindow().IsMouseLocked()) {
        const Engine::Vector2 look = actions.GetAxis2D(m_lookAction);
        m_fishYaw += look.x * kFishTurnSensitivity;
        m_fishPitch = std::clamp(m_fishPitch + look.y * kFishTurnSensitivity, -kFishMaxPitch, kFishMaxPitch);
    }
    if (m_bite.HasJustFinished()) {
        if (m_sounds != nullptr) {
            PlaySound(m_sounds->m_releaseSplash, true, m_hookPosition); // 魚が水に入る「ちゃぷ」
        }
        StartRipple(m_hookPosition, kRippleBiteSize);
        m_cast.Retrieve(); // 放し終えたら、浮きを手元へ戻して Idle へ（e6）
    }
}

void FishingRod::ApplyTuning() {
    const FishingTuning tuning = m_tuning != nullptr ? *m_tuning : FishingTuning{};
    m_bite.SetTuning(tuning.m_bite);
    m_cast.SetFloatSpeedScale(tuning.m_floatSpeedScale);
}

void FishingRod::PlaySound(const std::shared_ptr<const Engine::SoundClip>& clip, bool isAtWater, const Engine::Vector3& position) {
    if (clip == nullptr) {
        return;
    }
    Engine::Scene& scene = GetScene();
    Engine::GameObject* const object = scene.Resolve(isAtWater ? m_waterSoundObject : m_rodObject);
    Engine::AudioSource* const source = object != nullptr ? object->FindComponent<Engine::AudioSource>() : nullptr;
    if (source == nullptr) {
        return;
    }
    if (isAtWater) {
        object->GetTransform().SetLocalPosition(position); // 親の無い物なので、ローカルの位置がワールドの位置
    }
    const float volume = m_tuning != nullptr ? m_tuning->m_fishingVolume : FishingTuning{}.m_fishingVolume;
    source->PlayOneShot(clip, std::clamp(volume, 0.0f, 1.0f));
}

void FishingRod::UpdateVisuals() {
    Engine::Scene& scene = GetScene();
    Engine::GameObject* const rod = scene.Resolve(m_rodObject);
    Engine::GameObject* const line = scene.Resolve(m_lineObject);
    Engine::GameObject* const floatObject = scene.Resolve(m_floatObject);
    Engine::GameObject* fish = nullptr;
    for (std::size_t i = 0; i < m_fishObjects.size(); ++i) {
        Engine::GameObject* const object = scene.Resolve(m_fishObjects[i]);
        if (object != nullptr && i == static_cast<std::size_t>(m_fishKind)) {
            fish = object;
        }
        else if (object != nullptr) {
            object->SetActive(false);
        }
    }
    Engine::GameObject* const floatTop = scene.Resolve(m_floatTopObject);
    if (rod == nullptr || line == nullptr || floatObject == nullptr) {
        return;
    }
    rod->SetActive(m_isHeld);
    if (!m_isHeld) {
        line->SetActive(false);
        floatObject->SetActive(false);
        if (floatTop != nullptr) {
            floatTop->SetActive(false);
        }
        if (fish != nullptr) {
            fish->SetActive(false);
        }
        return;
    }
    const BitePhase phase = m_bite.GetPhase();
    const Engine::Transform& camera = GetGameObject().GetTransform();
    const Engine::Vector3 cameraPosition = camera.GetWorldPosition();
    const Engine::Quaternion cameraRotation = camera.GetWorldRotation();

    // 竿: カメラの中で、溜めるほど後ろへ傾ける。本当たりと巻く間は、前へ引かれて小さく揺れる（棒のまま。e4）
    Engine::Vector3 direction = kRodRestDirection + (kRodChargedDirection - kRodRestDirection) * m_cast.GetCharge();
    if (phase == BitePhase::Bite || phase == BitePhase::Reeling) {
        direction = kRodRestDirection + (kRodPulledDirection - kRodRestDirection) * 0.7f;
        direction.x += std::sin(m_time * kRodShakeRate) * kRodShakeAmount;
        direction.y += std::sin(m_time * kRodShakeRate * 0.73f) * kRodShakeAmount;
    }
    direction = direction.Normalized();
    const Engine::Vector3 localTip = kRodBase + direction * kRodLength;
    PlaceCylinder(rod->GetTransform(), kRodBase, localTip, kRodRadius);
    const Engine::Vector3 worldTip = cameraPosition + cameraRotation.Rotate(localTip);

    // 浮き: 流れている間は FishingCast の位置。つつきで小さく揺れ、本当たりで沈み、巻く間は手元へ寄る
    const bool isFloatShown = m_cast.HasFloat() && phase != BitePhase::Viewing && phase != BitePhase::Releasing;
    line->SetActive(isFloatShown);
    floatObject->SetActive(isFloatShown);
    if (floatTop != nullptr) {
        floatTop->SetActive(isFloatShown);
    }
    if (isFloatShown) {
        Engine::Vector3 floatPosition(m_cast.GetFloatX(), m_cast.GetFloatY(), m_cast.GetFloatZ());
        if (phase == BitePhase::Nibble) {
            floatPosition.y -= kNibbleBob * std::abs(std::sin(m_bite.GetPhaseTime() / FishingBite::kNibbleSeconds * 3.14159265f));
        }
        else if (phase == BitePhase::Bite) {
            floatPosition.y -= kBiteSink;
        }
        else if (phase == BitePhase::Reeling) {
            const Engine::Vector3 end = cameraPosition + cameraRotation.Rotate(kReelEndLocal);
            floatPosition = m_hookPosition + (end - m_hookPosition) * m_bite.GetReelProgress();
            floatPosition.y -= kBiteSink;
        }
        // 胴の半分を水に沈め、頭を上に出す。糸は頭に結ぶ
        floatObject->GetTransform().SetLocalPosition(floatPosition);
        const Engine::Vector3 topPosition = floatPosition + Engine::Vector3(0.0f, kFloatHalfLength + kFloatTopRadius * 0.6f, 0.0f);
        if (floatTop != nullptr) {
            floatTop->GetTransform().SetLocalPosition(topPosition);
            floatTop->GetTransform().SetLocalScale(Engine::Vector3(kFloatTopRadius, kFloatTopRadius * 1.3f, kFloatTopRadius));
        }
        PlaceCylinder(line->GetTransform(), worldTip, topPosition, kLineRadius);
    }

    // 魚: 眺める間は目の前に出し、放す間は手元から浮きのあった水面へ弧で戻る（e5、e6）
    if (fish == nullptr) {
        return;
    }
    const bool isFishShown = phase == BitePhase::Viewing || phase == BitePhase::Releasing;
    fish->SetActive(isFishShown);
    if (!isFishShown) {
        return;
    }
    const Engine::Vector3 hand = cameraPosition + cameraRotation.Rotate(kFishHandLocal);
    const Engine::Quaternion handRotation = Engine::Quaternion::FromEuler(m_fishPitch, m_fishYaw, 0.0f) * cameraRotation;
    Engine::Transform& fishTransform = fish->GetTransform();
    const float fishScale = m_fishSizeCm * 0.01f / FishSpecies::Get(m_fishKind).m_modelLength; // 大きさに合わせる（l1）
    fishTransform.SetLocalScale(Engine::Vector3(fishScale, fishScale, fishScale));
    if (phase == BitePhase::Viewing) {
        fishTransform.SetLocalPosition(hand);
        fishTransform.SetLocalRotation(handRotation);
        return;
    }
    const float t = std::clamp(m_bite.GetReleaseProgress(), 0.0f, 1.0f);
    Engine::Vector3 position = hand + (m_hookPosition - hand) * t;
    position.y += kReleaseArcHeight * 4.0f * t * (1.0f - t);
    fishTransform.SetLocalPosition(position);
    fishTransform.SetLocalRotation(handRotation);
}
