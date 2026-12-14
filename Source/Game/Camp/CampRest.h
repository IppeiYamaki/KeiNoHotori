#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Engine/Platform/InputActions.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Game/Camp/CampLayout.h"
#include "Game/Player/ValleyWalkRules.h"

struct GameSounds;

/// @brief 拠点で休む（テントで眠って朝へ。カメラの GameObject に付ける。計画 plan_day.md の d4。椅子に座る d7 もここに足す）。
/// @note  テントの入口の前（CampLayout::ComputeTentEntrance から kSleepReach の中）で、夕方より後なら E（パッドの Y）で眠る。
///        眠ると kFadeOutSeconds で暗くし、次の朝（DayCycle::kWakeHour）にして入口の前に立たせ、暗いまま kDarkSeconds 待ってから明るくする。
class CampRest final : public Engine::Component {
public:
    /// @brief 眠れる、入口の前の点からの距離（m）。
    static constexpr float kSleepReach = 2.0f;
    /// @brief 暗くする秒、暗いまま待つ秒、明るくする秒。
    static constexpr float kFadeOutSeconds = 2.0f;
    static constexpr float kDarkSeconds = 1.0f;
    static constexpr float kFadeInSeconds = 1.5f;

    /// @brief 椅子で時を早く進める倍率（d7 の問 9）。
    static constexpr float kFastForwardScale = 30.0f;

    /// @brief 案内の 3D の字を出す高さ（m）。椅子は座面から、テントは入口の前の地面から（S5b。字は点の上に乗る）。
    static constexpr float kChairGuideHeight = 0.55f;
    static constexpr float kTentGuideHeight = 1.3f;

    /// @brief 拠点と、時刻の持ち主と、椅子を決める（AddComponent の直後に呼ぶ）。
    /// @param campCenter テントの真ん中
    /// @param dayClock   DayClock の GameObject
    /// @param seats      椅子の座る所（CampLayout::ComputeSeats）
    /// @brief 鳴らす音（RiverScene の GameSounds を借りる。nullptr なら鳴らさない。plan_sounds.md）。
    void SetSounds(const GameSounds* sounds) { m_sounds = sounds; }
    void Setup(const WalkPosition& campCenter, Engine::GameObjectHandle dayClock, std::vector<CampSeat> seats);

    /// @brief 眠り終えた時に呼ぶ物（セーブ。d5）。
    void SetOnSlept(std::function<void()> onSlept) { m_onSlept = std::move(onSlept); }

    /// @brief 今の場所で出す案内（テントの前でなければ空）。
    [[nodiscard]] const std::wstring& GetGuideText() const { return m_guide; }
    /// @brief 今の案内を出す世界の点（椅子の上・テントの入口の前。座っている間と、案内が無い時は無し。S5b）。
    [[nodiscard]] const std::optional<Engine::Vector3>& GetGuideAnchor() const { return m_guideAnchor; }
    /// @brief 眠っている間か（歩きと見回しを止める）。
    [[nodiscard]] bool IsSleeping() const { return m_phase != Phase::Awake; }
    /// @brief 椅子の早送りをやめ、時計の速さを 1 倍に戻す（拠点へ戻る時。座りは FirstPersonWalker::Relocate がやめる。「拠点へ戻る」の R1）。
    void StopFastForward();

private:
    enum class Phase { Awake, FadingOut, Dark, FadingIn };

    void OnStart() override;
    void Update(float deltaTime) override;
    /// @brief 次の朝にして、入口の前に立たせる。
    void WakeUp();
    /// @brief 椅子に座る・立つ・早送り（眠っていない間に毎フレーム呼ぶ。案内を書いたら true）。
    bool UpdateSeats();

    WalkPosition m_campCenter;
    Engine::GameObjectHandle m_dayClock;
    Engine::GameObjectHandle m_fade;
    Engine::InputActionId m_interactAction;
    Engine::InputActionId m_fastForwardAction;
    std::vector<CampSeat> m_seats;
    Phase m_phase = Phase::Awake;
    float m_phaseTime = 0.0f;
    std::wstring m_guide;
    std::optional<Engine::Vector3> m_guideAnchor; ///< 案内を出す世界の点（S5b）
    std::function<void()> m_onSlept;
    const GameSounds* m_sounds = nullptr; ///< 鳴らす音（借用）
};
