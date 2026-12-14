#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "Engine/Platform/InputActions.h"
#include "Engine/Scene/Component.h"
#include "Game/Player/FootstepCadence.h"
#include "Game/Player/JumpMotion.h"
#include "Game/Player/SeatMotion.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Game/Player/ValleyWalkRules.h"

struct SceneryTuning;
struct GameSounds;

/// @brief 一人称の歩きと視点（カメラの GameObject に付ける。F2 の段 b）。
/// @note  WASD とマウス（パッドは左右のスティック）で歩いて見回し、C（パッドの B）で座る・立つ。座っている間は歩かない。
///        動かしてよいかは ValleyWalkRules が決める。マウスは、窓が開いただけでは取らず、窓をクリックしたときに固定する。
///        Alt を押す・フォーカスを失うと離し、戻っても自動では取らない（もう一度クリックする）。OnDestroy でも外す。
class FirstPersonWalker final : public Engine::Component {
public:
    /// @brief 立っているときの目の高さ（m）。
    static constexpr float kStandEyeHeight = 1.6f;
    /// @brief 座っているときの目の高さ（m）。
    static constexpr float kSitEyeHeight = 0.85f;

    /// @brief 歩く谷と、始めの位置と向きを決める（AddComponent の直後に呼ぶ）。
    /// @param data     谷の格子の値（借用。SceneFlow が持ち、Scene より長く生きる）
    /// @param position 始めの位置
    /// @param yaw      始めの左右の向き（ラジアン。0 が +Z、正が +X の側）
    /// @param pitch    始めの上下の向き（ラジアン。正が下）
    /// @param obstacles 置いた物の当たり（キャンプの道具など）
    void Setup(const ValleyData& data, const WalkPosition& position, float yaw, float pitch, std::vector<WalkObstacle> obstacles = {});

    /// @brief 足音を鳴らすようにする（Setup の後に呼ぶ。同じ GameObject に 2D の AudioSource を足す。段 f の f4）。
    /// @param sounds 足音（借用。RiverScene が持つ。nullptr なら鳴らさない）
    /// @param tuning つまみ（借用。SceneFlow が持つ。nullptr なら既定の音量）
    void SetFootsteps(const GameSounds* sounds, const SceneryTuning* tuning);

    /// @brief 立つ所と向きを替える（眠った後の朝、セーブから始める時。座っていれば立たせる。d4・d5）。
    void Teleport(const WalkPosition& position, float yaw, float pitch);
    /// @brief 拠点へ戻る時に置き直す（「拠点へ戻る」の R1。眠りの Teleport とは別）。
    /// @note  位置・向き・見下ろしのほか、足と目が追いつく高さ（地形の高さと立った目の高さ）、足音、跳び・落ち・地面の座り・椅子を全部初めの形にする。
    ///        歩く向きの入力が 1 度 0 になるまで歩かない（歩くキーを押したまま戻った時に、すぐ歩き出さない）。
    void Relocate(const WalkPosition& position, float yaw, float pitch);
    [[nodiscard]] const WalkPosition& GetPosition() const { return m_position; }
    /// @brief 歩きの決まり（Setup の前は nullptr。拠点へ戻る所の調べに使う）。
    [[nodiscard]] const ValleyWalkRules* GetRules() const { return m_rules.has_value() ? &*m_rules : nullptr; }

    /// @brief 椅子に座る（今の目の位置から座面の上へなめらかに動かし、向きを椅子の向きへ回す。見回しは左右 kSeatYawLimit まで。d7）。
    /// @note  座っている間の位置（GetPosition）は、立った時の所。CanSitOnSeat が false の間は何もしない。
    /// @param eye   座った時の目の位置
    /// @param yaw   椅子の向き（ラジアン）
    /// @param stand 立った時の所
    void SitOnSeat(const Engine::Vector3& eye, float yaw, const WalkPosition& stand);
    /// @brief 椅子から立つ（立つ所へなめらかに動く。向きは変えない）。
    /// @return 立ち始めたら true。座る動きの途中か、立つ所が塞がっていれば、座ったままで false（塞がっていれば、座るごとに Warn を 1 回出す）
    bool StandUp();
    /// @brief 椅子に座っているか（座る動きの途中も含む。立つ動きの途中は含まない）。
    [[nodiscard]] bool IsSeated() const { return m_seat.IsSeated(); }
    /// @brief 椅子に座れるか（座っておらず、立つ動きも終わっている）。
    [[nodiscard]] bool CanSitOnSeat() const { return m_seat.CanSit(); }

    /// @brief マウスの固定を外し、固定の頼みを下ろす（オプションを開く時。G01a ②）。
    void SuspendMouseCapture();
    /// @brief マウスを固定し直す（オプションを閉じる時。かからない時は頼みを残さず、今までどおりクリックで固定する）。
    void ResumeMouseCapture();

    /// @brief 座っている間の見回しの左右の限り（ラジアン。±100°）。
    static constexpr float kSeatYawLimit = 1.745f;
    [[nodiscard]] float GetYaw() const { return m_yaw; }

private:
    void OnStart() override;
    void OnDestroy() override;
    void Update(float deltaTime) override;

    /// @brief クリックでマウスを固定し、Alt かフォーカスを失ったときに離す。
    void UpdateMouseCapture();

    /// @brief 歩いている間、足音を鳴らす（座っている間と止まっている間は鳴らさない。f4）。
    void UpdateFootsteps(float deltaTime, bool isMoving, bool isRunning);
    /// @brief 足元の地面に合う足音を 1 つ鳴らす（歩きの 1 歩と、跳んだ後の着地）。
    void PlayFootstep();

    /// @brief 今の位置と向きを Transform に書く。
    void ApplyTransform();

    std::optional<ValleyWalkRules> m_rules; ///< 歩きの決まり（Setup で作る）
    std::vector<float> m_shoreDistances;    ///< 点ごとの水際までの距離（m。足音の地面を決める。Setup で作る）
    WalkPosition m_position;                ///< 今の水平の位置
    float m_yaw = 0.0f;                     ///< 左右の向き（ラジアン）
    float m_pitch = 0.0f;                   ///< 上下の向き（ラジアン）
    float m_eyeHeight = kStandEyeHeight;    ///< 今の目の高さ（立つ・座るの間はなめらかに変わる）
    float m_groundHeight = 0.0f;            ///< なめらかにした足の高さ（段差で視点が跳ねない。空にいる間は跳びの足の高さ）
    float m_footHeight = 0.0f;              ///< 地面にいる間の足の高さ（ワールド。地形か、乗っている岩・倒木の上。J3）
    bool m_isSitting = false;               ///< 座っているか（C で地面に座る）
    SeatMotion m_seat;                      ///< 椅子に座る・立つ時の目の動き（d7）
    bool m_hasWarnedStandBlocked = false;   ///< 立つ所が塞がっている Warn を、座ってから出したか
    bool m_isMouseCaptureWanted = false;    ///< クリックで固定を頼んでいるか
    bool m_isWaitingMoveRelease = false;    ///< Relocate の後、歩く向きの入力が 0 になるのを待っているか
    FootstepCadence m_footsteps;            ///< 足音を鳴らす時
    JumpMotion m_jump;                      ///< 跳び（Space。手の確かめの指摘 3）
    const GameSounds* m_sounds = nullptr;   ///< 足音（借用）
    const SceneryTuning* m_tuning = nullptr; ///< つまみ（借用）
    Engine::InputActionId m_moveAction;     ///< 操作 Move
    Engine::InputActionId m_lookAction;     ///< 操作 Look（マウス）
    Engine::InputActionId m_lookStickAction; ///< 操作 LookStick（右スティック）
    Engine::InputActionId m_sitAction;      ///< 操作 Sit
    Engine::InputActionId m_jumpAction;     ///< 操作 Jump
    Engine::InputActionId m_runAction;      ///< 操作 Run（走る）
    Engine::InputActionId m_captureMouseAction; ///< 操作 CaptureMouse
    Engine::InputActionId m_releaseMouseAction; ///< 操作 ReleaseMouse
};
