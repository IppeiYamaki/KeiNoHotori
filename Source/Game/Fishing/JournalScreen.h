#pragma once

#include <memory>
#include <string>

#include "Engine/Platform/InputActions.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Game/Fishing/FishingJournal.h"

namespace Engine {
    class Font;
} // namespace Engine

struct GameSounds;

/// @brief 釣りの手帳の画面と、釣った時の知らせ（カメラの GameObject に付ける。計画 plan_life.md の l2）。
/// @note  J で開く・閉じる。Esc では閉じるだけ（OptionsMenu が Close を呼び、オプションは開かない。G01a ③）。開いている間は、歩き・見回し・竿と持ち物の操作を止める（FirstPersonWalker と FishingRod と HandItems が IsOpen を読む）。
///        左のページは釣った魚の記録（新しい順）、右のページは種ごとの一番大きい魚と数（まだ釣っていない種は名前を伏せる）。
class JournalScreen final : public Engine::Component {
public:
    /// @brief 釣った知らせを出す秒。
    static constexpr float kNoticeSeconds = 3.0f;
    /// @brief 左のページに出す記録の数。
    static constexpr std::size_t kListedCatches = 14;

    /// @brief 字体と、セーブから読んだ手帳を渡す（AddComponent の直後に呼ぶ）。
    /// @param font     字体
    /// @param journal  手帳の中身
    /// @param dayClock DayClock の GameObject（釣った日と時刻を読む）
    /// @brief 鳴らす音（RiverScene の GameSounds を借りる。nullptr なら鳴らさない。plan_sounds.md）。
    void SetSounds(const GameSounds* sounds) { m_sounds = sounds; }
    void Setup(std::shared_ptr<Engine::Font> font, FishingJournal journal, Engine::GameObjectHandle dayClock);

    /// @brief 釣った魚を記録して、知らせを出す（FishingRod が眺め始めに呼ぶ）。
    /// @param kind      種
    /// @param sizeCm    大きさ（cm）
    /// @param z         釣った所の z（場所の区画）
    /// @param depth     釣った所の深さ（m）
    /// @param flowSpeed 釣った所の流れの速さ（m/s）
    void AddCatch(FishKind kind, float sizeCm, float z, float depth, float flowSpeed);
    /// @brief 焼いて食べた魚を手帳に残し、知らせを出す（たき火で魚を焼く段の c4）。
    void AddEaten(FishKind kind);
    /// @brief 画面の右上に知らせを出す（kNoticeSeconds の間）。
    void ShowNotice(const std::wstring& text);

    [[nodiscard]] bool IsOpen() const { return m_isOpen; }
    /// @brief 開いていれば閉じる（Esc。OptionsMenu が、オプションを開く代わりに呼ぶ。G01a ③）。
    void Close();
    [[nodiscard]] const FishingJournal& GetJournal() const { return m_journal; }

private:
    void OnStart() override;
    void Update(float deltaTime) override;
    /// @brief 手帳の字を、今の中身で書き直す。
    void Refresh();

    FishingJournal m_journal;
    Engine::GameObjectHandle m_dayClock;
    Engine::GameObjectHandle m_page;
    Engine::GameObjectHandle m_leftText;
    Engine::GameObjectHandle m_rightText;
    Engine::GameObjectHandle m_notice;
    Engine::InputActionId m_journalAction;
    float m_noticeTime = 0.0f;
    bool m_isOpen = false;
    const GameSounds* m_sounds = nullptr; ///< 鳴らす音（借用）
};
