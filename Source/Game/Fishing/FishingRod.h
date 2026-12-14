#pragma once

#include <array>
#include <memory>
#include <optional>
#include <string>

#include "Engine/Graphics/Model.h"
#include "Engine/Platform/InputActions.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Game/Fishing/FishingBite.h"
#include "Game/Fishing/FishingCast.h"
#include "Game/Fishing/FishSpecies.h"
#include "Game/River/RiverFlowField.h"

namespace Engine {
    class GraphicsDevice;
    class Material;
    class Mesh;
    class Shader;
    class SoundClip;
} // namespace Engine

struct FishingTuning;
struct GameSounds;

/// @brief 竿・糸・浮き・波紋の形（GameMain が読み込みのときに作り、SceneFlow が持つ）。
struct FishingVisuals final {
    std::shared_ptr<Engine::Mesh> m_cylinder;  ///< 半径 1、高さ 1 の円柱（Y が軸で、原点が真ん中。糸）
    std::shared_ptr<Engine::Mesh> m_sphere;    ///< 半径 1 の球（浮きの頭）
    std::shared_ptr<Engine::Mesh> m_rod;       ///< 竿（根元の半径 1 から先の半径 0.22 へ細くなる高さ 1 の管。Y が軸で、原点が真ん中。釣りを戻す段）
    std::shared_ptr<Engine::Mesh> m_sharpStick; ///< 先の尖った枝（根元の半径 1、高さ 1。Y が軸で、原点が真ん中。上の端が尖る。魚を焼く串）
    std::shared_ptr<Engine::Mesh> m_floatBody; ///< 浮きの胴（半径 1、高さ 2 の、両端の丸いカプセル）
    std::shared_ptr<Engine::Mesh> m_ring;      ///< 波紋の輪（輪の半径 1、太さ 0.04 の輪。Y が上）
    std::shared_ptr<Engine::Shader> m_shader;  ///< 標準の Pbr
};

/// @brief 竿・糸・浮き・波紋の形を作る（作れなかった形は nullptr）。
/// @param device GPU の装置
/// @param shader 標準の Pbr
[[nodiscard]] std::shared_ptr<FishingVisuals> CreateFishingVisuals(Engine::GraphicsDevice& device, std::shared_ptr<Engine::Shader> shader);

/// @brief 仮の竿で投げて、浮きを流し、当たりから放すまでを行う（カメラの GameObject に付ける。F2 の段 d と段 e）。
/// @note  マウスを固定している間の左ボタンを押して溜め、離して投げる。右ボタンで糸を上げる。座っていても立っていても使える。
///        本当たり（浮きが沈む）で左を押すと合わせ、左を押している間だけ巻き、手元で眺めて（マウスで魚を回す）、左で放す。
///        巻く・眺める・放す間は右を受けない。歩きと見回しを止めるかは FirstPersonWalker が IsBlockingWalk / IsBlockingLook で読む。
class FishingRod final : public Engine::Component {
public:
    /// @brief 流れと形を渡し、竿・糸・浮き・魚の物を作る（AddComponent の直後に呼ぶ）。
    /// @param data    谷の格子の値（借用。SceneFlow が持ち、Scene より長く生きる）
    /// @param visuals 形（借用。同じ）
    /// @param fish    釣れる魚のモデル（LoadModel の物。読めなかったら m_mesh が nullptr で、魚は出さない）
    /// @param sounds  釣りの音（借用。RiverScene が持つ。nullptr なら鳴らさない。段 f）
    /// @param tuning  つまみ（借用。SceneFlow が持つ。nullptr なら既定の値。段 f）
    /// @param water   浅い水の計算の GameObject（浮きを流す流れの元。空なら焼いた流れ。釣りを戻す段の問 1）
    /// @param fishes  釣れる魚のモデル（FishKind の順。読めなかった種は m_mesh が nullptr で、その種は眺めに出さない。l1）
    /// @brief 時刻と天気の持ち主（DayClock の GameObject。天気で当たりの間隔を替える。w6）。
    void SetDayClock(Engine::GameObjectHandle dayClock) { m_dayClock = dayClock; }
    void Setup(const ValleyData& data, const FishingVisuals& visuals, std::array<Engine::Model, FishSpecies::kCount> fishes, const GameSounds* sounds,
        const FishingTuning* tuning, Engine::GameObjectHandle water = {});

    /// @brief 竿を持つか（持ち物のリングで竿を選んだ時だけ true。false にすると、浮きが水にあれば糸を上げ、竿を隠し、操作を受けない。d3r の問 15・16）。
    void SetHeld(bool isHeld);
    /// @brief 撮りの道具: 竿を持っている間の最初の Update で、向いている方へ charge（0〜1）の溜めで投げる（環境変数 G01_SHOT_FISHING の時だけ RiverScene が呼ぶ。
    ///        マウスを固定しなくても投げる。ポートフォリオの写真 S09 のため。2026-11-28）。
    void CastForShot(float charge);
    [[nodiscard]] bool IsHeld() const { return m_isHeld; }
    /// @brief まだ魚が掛かっていない糸をやめる（拠点へ戻る時。「拠点へ戻る」の R1）。
    /// @note  溜め・飛んでいる糸・流れている浮き・つつき・まだ合わせていない当たり・リールの音・波紋を、全部初めの形にする。竿は持ったまま。
    /// @return やめたら true。魚が掛かっている間（巻く・眺める・放す）は、何も変えずに false
    bool CancelUnhookedLine();

    /// @brief 今の状態で次にできる 1 手の案内（画面の下に出す。釣りを戻す段の「変える所 7」）。
    /// @note  キーとボタンの字は、今の割り当てから作る（G01a ⑤）。
    [[nodiscard]] std::wstring GetGuideText() const;

    /// @brief 歩けないか（巻く・眺める・放す間。e7）。
    [[nodiscard]] bool IsBlockingWalk() const { return m_bite.IsFishHooked(); }
    /// @brief 見回せないか（眺める間。マウスは魚を回す。e5）。
    [[nodiscard]] bool IsBlockingLook() const { return m_bite.GetPhase() == BitePhase::Viewing; }

private:
    void OnStart() override;
    void Update(float deltaTime) override;

    /// @brief 入力で投げる・上げる。
    /// @param canUseButtons マウスを前のフレームから固定しているか
    void UpdateInput(bool canUseButtons);
    /// @brief 当たりから放すまでを進める。
    void UpdateBite(float deltaTime, bool canUseButtons);
    /// @brief 竿の傾きと、糸・浮き・魚の形を今の状態に合わせる。
    void UpdateVisuals();
    /// @brief つまみを、投げる・当たりの決まりに渡す。
    void ApplyTuning();
    /// @brief 音を鳴らす（音が無いか、鳴らす物が無ければ何もしない）。
    /// @param clip      鳴らす音
    /// @param isAtWater 水の音か（true なら position で 3D に鳴らし、false なら竿の音として 2D で鳴らす）
    /// @param position  水の音の位置
    void PlaySound(const std::shared_ptr<const Engine::SoundClip>& clip, bool isAtWater, const Engine::Vector3& position);
    /// @brief 水面に波紋の輪を出す（広がりながら薄くなる）。
    /// @param position 水面の位置
    /// @param size     広がり切った半径（m）
    void StartRipple(const Engine::Vector3& position, float size);
    /// @brief 波紋の輪を広げて薄くする。
    void UpdateRipple(float deltaTime);

    std::optional<RiverFlowField> m_flow;   ///< 流れ（Setup で作る）
    FishingCast m_cast;                     ///< 投げて流す決まり
    FishingBite m_bite;                     ///< 当たりから放すまでの決まり
    Engine::GameObjectHandle m_rodObject;   ///< 竿（カメラの子）
    Engine::GameObjectHandle m_lineObject;  ///< 糸
    Engine::GameObjectHandle m_floatObject; ///< 浮き
    std::array<Engine::GameObjectHandle, FishSpecies::kCount> m_fishObjects; ///< 魚（種ごと。無ければ空。l1）
    FishKind m_fishKind = FishKind::Iwana;  ///< 掛かった魚の種
    float m_fishSizeCm = 18.0f;             ///< 掛かった魚の大きさ（cm）
    std::uint32_t m_fishRandom = 0x9E3779B9u; ///< 種と大きさを選ぶ乱数の状態
    std::uint32_t m_valleyCountZ = 0;       ///< 谷の z の点の数（上流の度合いに使う）
    Engine::GameObjectHandle m_waterSoundObject; ///< 水の音を鳴らす所（鳴らす前に動かす。3D）
    Engine::GameObjectHandle m_reelSoundObject;  ///< リールを巻く音のループ（2D。巻いている間だけ音量を上げる。plan_sounds.md の 19）
    Engine::InputActionId m_keepAction;          ///< 眺める間に持ち帰る（E。たき火で魚を焼く段の c1）
    float m_splashTimer = 1.0f;                  ///< 巻いている間に、次に魚が跳ねる音までの秒（20）
    Engine::GameObjectHandle m_floatTopObject; ///< 浮きの頭（赤）
    Engine::GameObjectHandle m_rippleObject;   ///< 波紋の輪
    Engine::GameObjectHandle m_waterObject;    ///< 浅い水の計算（浮きを流す流れの元）
    std::shared_ptr<Engine::Material> m_rippleMaterial; ///< 波紋の輪の材質（薄くするため、アルファを毎フレーム替える）
    float m_rippleTime = -1.0f;               ///< 波紋が出てからの秒（負なら出ていない）
    float m_rippleSize = 0.5f;                ///< 波紋が広がり切った半径（m）
    const GameSounds* m_sounds = nullptr;   ///< 釣りの音（借用）
    const FishingTuning* m_tuning = nullptr; ///< つまみ（借用）
    Engine::InputActionId m_castAction;     ///< 操作 Cast（左ボタン。合わせる・巻く・放すにも使う）
    Engine::InputActionId m_retrieveAction; ///< 操作 Retrieve（右ボタン）
    Engine::InputActionId m_lookAction;     ///< 操作 Look（眺める間、魚を回す）
    Engine::Vector3 m_hookPosition;         ///< 合わせたときの浮きの位置（巻き始めと、放す先）
    float m_fishYaw = 0.0f;                 ///< 眺める魚の左右の回り（ラジアン）
    float m_fishPitch = 0.0f;               ///< 眺める魚の上下の回り（ラジアン）
    float m_time = 0.0f;                    ///< 竿と浮きの揺れに使う時間（秒）
    bool m_wasMouseLocked = false;
    bool m_hasShotCast = false;             ///< 撮りの道具の投げを待っているか（CastForShot）
    float m_shotCharge = 0.0f;              ///< その溜め（0〜1）
    bool m_isHeld = true;                   ///< 竿を持っているか（d3r）          ///< 前のフレームにマウスを固定していたか（固定に使ったクリックで投げ始めない）
    Engine::GameObjectHandle m_dayClock; ///< 時刻と天気の持ち主（w6）
};
