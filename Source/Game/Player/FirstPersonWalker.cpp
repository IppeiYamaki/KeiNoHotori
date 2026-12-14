#include "Game/Player/FirstPersonWalker.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

#include "Engine/Scene/Components/AudioSource.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Game/Camp/CampRest.h"
#include "Game/Fishing/FishingRod.h"
#include "Game/Fishing/JournalScreen.h"
#include "Game/Items/HandItems.h"
#include "Game/SceneryTuning.h"
#include "Game/GameActions.h"
#include "Game/Sounds/GameSounds.h"

namespace {
    /// @brief マウスの感度（1 画素あたりのラジアン）。
    constexpr float kMouseSensitivity = 0.0022f;
    /// @brief 右スティックの回る速さ（ラジアン/秒）。
    constexpr float kStickLookSpeed = 1.8f;
    /// @brief 見上げ・見下ろしの限界（ラジアン。約 85 度）。
    constexpr float kMaxPitch = 1.48f;
    /// @brief 走る間の速さの倍率（Shift か左スティックの押し込みを押している間。歩き 2.5 m/s の 2 倍で 5.0 m/s。仮の値）。
    constexpr float kRunSpeedScale = 2.0f;
    /// @brief 目の高さが立つ・座るの間で追いつく速さ（1/秒）。
    constexpr float kEyeHeightRate = 6.0f;
    /// @brief 地面の高さに視点が追いつく速さ（1/秒）。
    constexpr float kGroundFollowRate = 14.0f;
    /// @brief 歩いたと見なす、1 フレームの一番短い動き（m。壁に押し付けている間に足音を鳴らさない）。
    constexpr float kMinStepDistance = 1e-4f;
    /// @brief 地面にいる間に、足元がこれより下がったら落ち始める（m。岩や倒木の上から外へ歩いた時。J3）。
    constexpr float kFallStartHeight = 0.15f;

    /// @brief 経過時間に依らない、指数の近づき方の割合。
    [[nodiscard]] float ApproachFactor(float rate, float deltaTime) { return 1.0f - std::exp(-rate * deltaTime); }
} // namespace

void FirstPersonWalker::Setup(const ValleyData& data, const WalkPosition& position, float yaw, float pitch, std::vector<WalkObstacle> obstacles) {
    m_rules.emplace(data);
    m_rules->SetObstacles(std::move(obstacles));
    m_shoreDistances = ComputeValleyShoreDistances(data.m_waterLevels); // 足音の地面（川原の石）を決める
    m_position = position;
    m_yaw = yaw;
    m_pitch = std::clamp(pitch, -kMaxPitch, kMaxPitch);
    m_groundHeight = m_rules->SampleHeight(m_position);
    m_footHeight = m_groundHeight;
    ApplyTransform();
}

void FirstPersonWalker::SetFootsteps(const GameSounds* sounds, const SceneryTuning* tuning) {
    m_sounds = sounds;
    m_tuning = tuning;
    if (GetGameObject().FindComponent<Engine::AudioSource>() == nullptr) {
        GetGameObject().AddComponent<Engine::AudioSource>();
    }
}

void FirstPersonWalker::OnStart() {
    const Engine::InputActions& actions = GetInputActions();
    m_moveAction = GameActions::Find(actions, GameActions::kMove);
    m_lookAction = GameActions::Find(actions, GameActions::kLook);
    m_lookStickAction = GameActions::Find(actions, GameActions::kLookStick);
    m_sitAction = GameActions::Find(actions, GameActions::kSit);
    m_jumpAction = GameActions::Find(actions, GameActions::kJump);
    m_runAction = GameActions::Find(actions, GameActions::kRun);
    m_captureMouseAction = GameActions::Find(actions, GameActions::kCaptureMouse);
    m_releaseMouseAction = GameActions::Find(actions, GameActions::kReleaseMouse);
}

void FirstPersonWalker::OnDestroy() { GetServices().SetMouseLocked(false); }

void FirstPersonWalker::Teleport(const WalkPosition& position, float yaw, float pitch) {
    m_position = position;
    m_yaw = yaw;
    m_pitch = pitch;
    m_isSitting = false;
    m_seat = SeatMotion{};
    m_jump.Cancel();
    if (m_rules.has_value()) {
        m_footHeight = m_rules->SampleHeight(m_position);
    }
    ApplyTransform();
}

void FirstPersonWalker::Relocate(const WalkPosition& position, float yaw, float pitch) {
    m_position = position;
    m_yaw = yaw;
    m_pitch = std::clamp(pitch, -kMaxPitch, kMaxPitch);
    m_isSitting = false;
    m_seat = SeatMotion{};
    m_hasWarnedStandBlocked = false;
    m_jump = JumpMotion{}; // 跳び・落ちと、落ちる時の足の値も初めに
    m_footsteps = FootstepCadence{}; // 途中の足音を遅れて鳴らさない（歩き始めは今と同じ、半分の時間で 1 歩目）
    m_eyeHeight = kStandEyeHeight;
    if (m_rules.has_value()) {
        m_footHeight = m_rules->SampleHeight(m_position); // 戻る所は地面の上（CampReturnRules::CanStandAndStep）
        m_groundHeight = m_footHeight;                    // 明るくなってから視点が滑らないように、すぐ合わせる
    }
    m_isWaitingMoveRelease = true;
    ApplyTransform();
}

void FirstPersonWalker::SitOnSeat(const Engine::Vector3& eye, float yaw, const WalkPosition& stand) {
    // 今の目の位置から動かし始める（位置を立つ所に替えても、目は飛ばない）
    if (!m_seat.Sit(GetGameObject().GetTransform().GetLocalPosition(), m_yaw, eye, yaw)) {
        return;
    }
    m_hasWarnedStandBlocked = false;
    m_isSitting = false;
    m_jump.Cancel();
    m_position = stand; // 立つ時に出る所（座っている間は歩かない。セーブにもこの位置を書く）
    if (m_rules.has_value()) {
        m_footHeight = m_rules->SampleHeight(m_position);
        m_groundHeight = m_footHeight;
    }
}

bool FirstPersonWalker::StandUp() {
    if (!m_seat.IsSettled()) {
        return false;
    }
    // 立つ所は読み込みの時に決めてあり、当たりは遊んでいる間に変わらない。それでも塞がっていたら、勝手に位置を変えずに座ったままにする
    if (m_rules.has_value() && !m_rules->CanStandAt(m_position, m_footHeight)) {
        if (!m_hasWarnedStandBlocked) {
            ENGINE_LOG_WARN("FirstPersonWalker could not stand up because the place in front of the seat is blocked.");
            m_hasWarnedStandBlocked = true;
        }
        return false;
    }
    return m_seat.Stand();
}

void FirstPersonWalker::Update(float deltaTime) {
    if (!m_rules.has_value()) {
        return;
    }
    UpdateMouseCapture();
    const Engine::InputActions& actions = GetInputActions();
    // 釣りで魚が掛かっている間は歩けず、眺める間は見回せない（マウスは魚を回す。段 e の e5、e7）
    const FishingRod* const rod = GetGameObject().FindComponent<FishingRod>();
    const CampRest* const rest = GetGameObject().FindComponent<CampRest>();
    const JournalScreen* const journal = GetGameObject().FindComponent<JournalScreen>();
    const bool isResting = (rest != nullptr && rest->IsSleeping()) || (journal != nullptr && journal->IsOpen()); // 眠っている間と、手帳を開いている間は、歩きも見回しも止める（d4・l2）
    const bool isWalkBlocked = (rod != nullptr && rod->IsBlockingWalk()) || isResting;
    const HandItems* const items = GetGameObject().FindComponent<HandItems>();
    const bool isLookBlocked = (rod != nullptr && rod->IsBlockingLook()) || (items != nullptr && items->IsBlockingLook()) || isResting; // リングの間は見回さない（d3r の問 13）
    // マウスで見回すのは固定している間だけ（フォーカスの無い窓の上を通ったカーソルや、Debug の道具を触る動きで視点を回さない）
    const Engine::Vector2 look = GetServices().GetWindow().IsMouseLocked() && !isLookBlocked ? actions.GetAxis2D(m_lookAction) : Engine::Vector2::Zero();
    const Engine::Vector2 stick = isLookBlocked ? Engine::Vector2::Zero() : actions.GetAxis2D(m_lookStickAction);
    m_yaw += look.x * kMouseSensitivity + stick.x * kStickLookSpeed * deltaTime;
    // 椅子: 座る間は向きを椅子の向きへ回し、座っている間は左右 ±100° までにする。歩くキーを押すと立つ（d7 の問 7・8）
    const bool wasSettled = m_seat.IsSettled();
    m_seat.Update(deltaTime);
    if (m_seat.IsSeated()) {
        if (!wasSettled) {
            m_yaw = m_seat.ComputeSittingYaw();
        }
        else {
            const float offset = std::clamp(std::remainder(m_yaw - m_seat.GetSeatYaw(), 6.28318530718f), -kSeatYawLimit, kSeatYawLimit);
            m_yaw = m_seat.GetSeatYaw() + offset;
        }
        const Engine::Vector2 move = actions.GetAxis2D(m_moveAction);
        if (m_seat.IsSettled() && std::hypot(move.x, move.y) > 0.5f) {
            static_cast<void>(StandUp());
        }
    }
    // マウスは下が正、スティックは上が正。pitch は下が正
    m_pitch = std::clamp(m_pitch + look.y * kMouseSensitivity - stick.y * kStickLookSpeed * deltaTime, -kMaxPitch, kMaxPitch);

    if (actions.IsPressed(m_sitAction) && m_seat.CanSit() && !m_jump.IsAirborne()) {
        m_isSitting = !m_isSitting;
    }
    // 跳ぶ: 立って歩ける間だけ（座っている間、椅子、釣りの魚が掛かっている間、眠り・手帳の間は跳ばない）
    if (actions.IsPressed(m_jumpAction) && !m_isSitting && !isWalkBlocked && m_seat.CanSit()) {
        static_cast<void>(m_jump.Start(m_footHeight));
    }
    bool isMoving = false;
    const bool isRunning = actions.IsDown(m_runAction);
    // 拠点へ戻った後は、歩く向きの入力が 1 度 0 になるまで歩かない（遊びの中の値は Input が 0 にする）
    if (m_isWaitingMoveRelease && actions.GetAxis2D(m_moveAction) == Engine::Vector2::Zero()) {
        m_isWaitingMoveRelease = false;
    }
    if (!m_isSitting && !isWalkBlocked && m_seat.CanSit() && !m_isWaitingMoveRelease) {
        const Engine::Vector2 move = actions.GetAxis2D(m_moveAction);
        const float sinYaw = std::sin(m_yaw);
        const float cosYaw = std::cos(m_yaw);
        const float speedScale = isRunning ? kRunSpeedScale : 1.0f;
        const WalkPosition before = m_position;
        m_position = m_rules->Step(m_position, move.x * cosYaw + move.y * sinYaw, -move.x * sinYaw + move.y * cosYaw, deltaTime, speedScale,
            m_jump.IsAirborne() ? m_jump.GetFootHeight() : m_footHeight);
        isMoving = std::hypot(m_position.m_x - before.m_x, m_position.m_z - before.m_z) > kMinStepDistance;
    }
    // 足の高さ（J3）: 足元は、地形と、足の下にある乗れる物（岩・倒木）の上の高い方。空にいる間は跳び・落ちで進め、足元に着いたら着地する。
    // 地面にいる間に足元が kFallStartHeight より下がったら（岩の上から外へ歩いた）、落ち始める
    bool hasLanded = false;
    if (m_jump.IsAirborne()) {
        const float support = m_rules->SampleSupportHeight(m_position, m_jump.GetFootHeight());
        hasLanded = m_jump.Update(deltaTime, support);
        if (hasLanded) {
            m_footHeight = support;
        }
    }
    else {
        const float support = m_rules->SampleSupportHeight(m_position, m_footHeight);
        if (support < m_footHeight - kFallStartHeight) {
            m_jump.StartFall(m_footHeight);
            static_cast<void>(m_jump.Update(deltaTime, support));
        }
        else {
            m_footHeight = support;
        }
    }
    UpdateFootsteps(deltaTime, isMoving && !m_jump.IsAirborne(), isRunning); // 空にいる間は足音を鳴らさない
    if (hasLanded) {
        PlayFootstep(); // 着地の音
    }
    m_eyeHeight += ((m_isSitting ? kSitEyeHeight : kStandEyeHeight) - m_eyeHeight) * ApproachFactor(kEyeHeightRate, deltaTime);
    if (m_jump.IsAirborne()) {
        m_groundHeight = m_jump.GetFootHeight(); // 空にいる間は、そのまま
    }
    else {
        m_groundHeight += (m_footHeight - m_groundHeight) * ApproachFactor(kGroundFollowRate, deltaTime); // 段差で視点が跳ねない
    }
    ApplyTransform();
}

void FirstPersonWalker::UpdateMouseCapture() {
    const Engine::InputActions& actions = GetInputActions();
    const Engine::EngineServices& services = GetServices();
    if (m_isMouseCaptureWanted) {
        // 頼んでいるのに外れているのは、フォーカスを失ったか、Debug の道具を触っている間。Window が自動でかけ直さないように、頼みを下ろす
        if (actions.IsPressed(m_releaseMouseAction) || !services.GetWindow().IsMouseLocked()) {
            services.SetMouseLocked(false);
            m_isMouseCaptureWanted = false;
        }
    }
    else if (actions.IsPressed(m_captureMouseAction)) {
        ResumeMouseCapture();
    }
}

void FirstPersonWalker::SuspendMouseCapture() {
    GetServices().SetMouseLocked(false);
    m_isMouseCaptureWanted = false;
}

void FirstPersonWalker::ResumeMouseCapture() {
    const Engine::EngineServices& services = GetServices();
    services.SetMouseLocked(true);
    m_isMouseCaptureWanted = services.GetWindow().IsMouseLocked();
    if (!m_isMouseCaptureWanted) {
        services.SetMouseLocked(false); // かけられない間（Debug の編集中・窓が前面でない時など）は、頼みを残さない
    }
}

void FirstPersonWalker::UpdateFootsteps(float deltaTime, bool isMoving, bool isRunning) {
    if (m_footsteps.Update(deltaTime, isMoving, isRunning)) {
        PlayFootstep();
    }
}

void FirstPersonWalker::PlayFootstep() {
    if (m_sounds == nullptr) {
        return;
    }
    Engine::AudioSource* const source = GetGameObject().FindComponent<Engine::AudioSource>();
    // 地面（浅瀬・川原の石・土と落ち葉）で音を選び、同じ音を続けない（plan_sounds.md）
    float shoreDistance = 1.0e9f;
    const auto cellX = static_cast<std::int64_t>(std::lround(m_position.m_x / ValleyData::kCellSize));
    const auto cellZ = static_cast<std::int64_t>(std::lround(m_position.m_z / ValleyData::kCellSize));
    if (cellX >= 0 && cellZ >= 0 && cellX < ValleyData::kSampleCountX && cellZ < ValleyData::kSampleCountZ && !m_shoreDistances.empty()) {
        shoreDistance = m_shoreDistances[static_cast<std::size_t>(cellZ) * ValleyData::kSampleCountX + static_cast<std::size_t>(cellX)];
    }
    const float waterDepth = m_rules.has_value() ? m_rules->SampleWaterDepth(m_position) : 0.0f;
    const std::uint32_t step = m_footsteps.GetStepCount();
    const std::shared_ptr<const Engine::SoundClip>& clip = m_sounds->GetFootstep(FootstepCadence::ChooseSurface(waterDepth, shoreDistance, step), FootstepCadence::ChooseVariant(step));
    if (source == nullptr || clip == nullptr) {
        return;
    }
    const float volume = m_tuning != nullptr ? m_tuning->m_footstepVolume : SceneryTuning{}.m_footstepVolume;
    source->PlayOneShot(clip, std::clamp(volume, 0.0f, 1.0f));
}

void FirstPersonWalker::ApplyTransform() {
    Engine::Transform& transform = GetGameObject().GetTransform();
    const Engine::Vector3 standing(m_position.m_x, m_groundHeight + m_eyeHeight, m_position.m_z);
    // 椅子に座る・立つの間は、座る前の所・座面の上・立つ所の間をなめらかに動く（d7）
    transform.SetLocalPosition(m_seat.ComputeEye(standing));
    transform.SetLocalRotation(Engine::Quaternion::FromEuler(m_pitch, m_yaw, 0.0f));
}
