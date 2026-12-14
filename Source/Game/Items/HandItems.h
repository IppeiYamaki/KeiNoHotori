#pragma once

#include <memory>
#include <string>

#include "Engine/Platform/InputActions.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Game/Items/FlashlightPresets.h"
#include "Game/Items/ItemRing.h"

namespace Engine {
    class Texture;
} // namespace Engine

struct GameSounds;

/// @brief 持ち物のリングと、手に持つ物（手・釣り竿・懐中電灯）の切り替え（カメラの GameObject に付ける。計画 plan_day.md の d3・d3r）。
/// @note  Tab（パッドの LB）を押している間だけ、画面の真ん中にリングを出す。マウスの向きが区切りに入った時点で、すぐ持ち替える（問 12）。
///        リングの間は見回しだけ止め、歩きと時間はそのまま（問 13）。懐中電灯は持つと点き、持っている間の左クリックで点け消しする（問 14）。
///        竿はリングで持った時だけ見えて投げられる（問 15）。浮きが水にある時に替えたら、竿が糸を上げる。魚が掛かっている間は替えない（問 16）。
class HandItems final : public Engine::Component {
public:
    // 懐中電灯の光（スポット。影なし。FW12 の点光源とスポットは影を落とさない）の強さ・届く距離・角度は FlashlightPresets（S3 の続き）
    /// @brief 懐中電灯が視線に追いつく速さ（1/秒。大きいほど遅れが小さい）。
    static constexpr float kFlashlightFollowRate = 12.0f;
    /// @brief リングの大きさ（基準の解像度 1280 × 720 の画素）。
    static constexpr float kRingSize = 360.0f;

    /// @brief リングの絵と始めの持ち物を決める（AddComponent の直後に呼ぶ）。
    /// @param baseTexture      リングの絵（ItemRing_Base.png。nullptr ならリングを描かないが、選ぶことはできる）
    /// @param highlightTexture 選んだ区切りを明るくする絵（ItemRing_Highlight.png）
    /// @param item             始めの持ち物
    /// @brief 鳴らす音（RiverScene の GameSounds を借りる。nullptr なら鳴らさない。plan_sounds.md）。
    void SetSounds(const GameSounds* sounds) { m_sounds = sounds; }
    void Setup(std::shared_ptr<Engine::Texture> baseTexture, std::shared_ptr<Engine::Texture> highlightTexture, HeldItem item);

    [[nodiscard]] HeldItem GetItem() const { return m_item; }
    /// @brief 持ち物を替える（竿の糸を上げる、懐中電灯を点けるなども行う。魚が掛かっている間は替えず false）。
    bool SetItem(HeldItem item);
    /// @brief リングが出ているか（見回しを止める。FirstPersonWalker が読む）。
    [[nodiscard]] bool IsBlockingLook() const { return m_isRingOpen; }
    /// @brief 懐中電灯が点いているか。
    [[nodiscard]] bool IsFlashlightOn() const { return m_isFlashlightOn; }
    /// @brief 懐中電灯の位置と向きを、今のカメラにすぐ合わせる（拠点へ戻った時に、光だけ遅れて動かない。点け消しは変えない。「拠点へ戻る」の R1）。
    void SnapFlashlight();
    /// @brief 今の持ち物で次にできる 1 手の案内（画面の下に出す）。
    [[nodiscard]] const std::wstring& GetGuideText();

private:
    void OnStart() override;
    void Update(float deltaTime) override;

    /// @brief リングの絵を出す・隠す、選んだ区切りを明るくする。
    void UpdateRingVisual();
    /// @brief 懐中電灯の位置と向きを視線に少し遅れて合わせ、点け消しを当てる。
    void UpdateFlashlight(float deltaTime);

    ItemRing m_ring;
    HeldItem m_item = HeldItem::Hand;
    bool m_isRingOpen = false;
    bool m_isFlashlightOn = false;
    FlashlightValues m_flashlightValues = FlashlightPresets::kCurrent; ///< 懐中電灯の光の値（Setup で環境変数 G01_FLASHLIGHT から選ぶ。手の確かめの間だけ）
    std::wstring m_guide;
    Engine::GameObjectHandle m_ringBase;
    Engine::GameObjectHandle m_ringHighlight;
    Engine::GameObjectHandle m_flashlight;
    Engine::InputActionId m_ringAction;
    Engine::InputActionId m_castAction;
    Engine::InputActionId m_lookAction;
    bool m_wasMouseLocked = false;
    const GameSounds* m_sounds = nullptr; ///< 鳴らす音（借用）
};
