#pragma once

#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Game/Camp/CampLayout.h"
#include "Game/Camp/CampReturnRules.h"
#include "Game/Player/ValleyWalkRules.h"

class OptionsPause;
struct ValleyTrails;

/// @brief 「拠点へ戻る」の持ち主（カメラの GameObject に付ける。R1・R2。計画 plan_return_camp2.md）。
/// @note  谷を開いた後、毎フレーム少しずつ戻る所を調べ（CampReturnSearch）、終わったら結果を Info に残す。
///        戻れるかは GetRefusal。確認の画面（CampReturnConfirm）の「戻る」で Begin を呼ぶと、オプションを開いたまま（時を止めたまま）、
///        時の倍率を掛けない秒で暗くし（CampReturnFade）、真っ黒の間に移し、明るくし終えたら IsReturning を false にする（OptionsMenu がそれを見て閉じる）。
///        今すぐ移すだけなら RelocateNow。
///        持ち物・かごの魚・串・手帳・日時・天気・明かりの点け消しは読み直さず、セーブもしない（次のふつうのセーブで新しい場所が残る）。
class CampReturn final : public Engine::Component {
public:
    /// @brief 拠点と椅子と獣道を決め、調べを初めからにする（AddComponent の直後に呼ぶ。FirstPersonWalker の Setup の後）。
    /// @param campCenter 拠点の真ん中（テントの真ん中）
    /// @param seats      椅子（CampLayout::ComputeSeats）
    /// @param trails     獣道（借用。SceneFlow の谷が持ち、Scene より長く生きる。nullptr なら目印が無く、どこへも戻れない）
    void Setup(const WalkPosition& campCenter, const std::vector<CampSeat>& seats, const ValleyTrails* trails);

    /// @brief 今戻れるか（戻れなければ、その訳）。
    [[nodiscard]] CampReturnRefusal GetRefusal() const;
    /// @brief 戻る途中かを決める（ほかの動きの途中に、戻れなくする。Begin の間は、これと別に戻れない）。
    void SetBusy(bool isBusy) { m_isBusy = isBusy; }

    /// @brief 暗くして拠点へ戻り始める（R2。確認の画面の「戻る」から）。
    /// @param pause オプションを開いている間の決まり（借用。BeginReturning で、戻っている間の印を立てる）
    /// @return 始めたか（戻れないか、オプションが開いていなければ false で、何も変えない）
    bool Begin(OptionsPause& pause);
    /// @brief 暗くして戻る途中か（Begin から、明るくし終えるまで）。
    [[nodiscard]] bool IsReturning() const { return m_fade.IsActive(); }

    /// @brief 今すぐ拠点へ移す（糸をやめ、早送りをやめ、歩きを置き直し、明かりを合わせる）。
    /// @return 移したら true。GetRefusal が None でないか、今の当たりで立てる所が無ければ、何も変えずに false（無ければ Warn を残す）
    bool RelocateNow();

private:
    void OnDestroy() override;
    void Update(float deltaTime) override;
    /// @brief 暗くする手順を 1 フレーム進める（Begin の後だけ）。
    void UpdateFade();
    /// @brief 拠点へ移す（訳は見ない。RelocateNow と、暗くする手順の真っ黒の間から）。
    bool MoveToCamp();

    /// @brief 調べの結果を Info に残す（候補ごとの立てるか・着いた目印・コマの数と、かかった時間）。
    void LogResults() const;

    const ValleyTrails* m_trails = nullptr; ///< 獣道（借用）
    CampReturnSearch m_search;              ///< 戻る所の調べ
    bool m_isBusy = false;                  ///< ほかの動きの途中か
    CampReturnFade m_fade;                  ///< 暗くする手順（R2）
    Engine::GameObjectHandle m_fadeObject;  ///< 戻る時の ScreenFade（Setup で作る。Scene が持つ）
    OptionsPause* m_pause = nullptr;        ///< Begin で受けた物（借用。GameMain が持つ。戻る途中で下りる時だけ EndReturning を呼ぶ）
    double m_searchMilliseconds = 0.0;      ///< 調べにかかった時間の合計（ms。Info に残す）
    int m_searchFrames = 0;                 ///< 調べに使ったゲームのフレームの数
};
