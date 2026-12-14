#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "Engine/Platform/InputActions.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Game/Ui/MenuButtons.h"

namespace Engine {
    class Font;
} // namespace Engine

class OptionsPause;
struct KeyBindingAccess;

/// @brief Esc で開くオプション（G01a ②・③。RiverScene ではカメラの GameObject（FirstPersonWalker と CampRest と同じ物）に、TitleScene ではカメラに付ける）。
/// @note  操作 Options で開き、開いている間に Options か MenuBack で閉じる。手帳（JournalScreen）を開いている時は、手帳を閉じるだけで開かない。タイトルでは、TitleScene の「オプション」のボタンからも開く（Open）。
///        画面は、真ん中の板と見出しと、MenuButtons::BuildOptions のボタン（続ける・キーの割り当て・タイトルへ・ゲームを終わる）。「キーの割り当て」は、
///        同じ GameObject に付けた KeyBindingsPanel を開き、それが開いている間と閉じたフレームは、ボタンも Esc も読まない（G01a ④）。ボタンは操作 MenuClick
///        （左ボタン。替えない）で押し、マウスが上にいるボタンは色を変える。開いたフレームのクリックでは押さない。
///        川辺では、開いている間は時を止め（Time::SetTimeScale(0)。閉じたら前の値に戻す）、マウスの固定を外す（閉じたら、固定していた時だけ固定し直す）。
///        タイトルでは時もマウスも触らない。遊びの操作の組（Play と Flow）は、GameMain が OptionsPause を見て止める。
///        テントで眠っている間と、場面の切り替えを始めた後（OptionsPause::SetBlocked）は開かない。場面が下りる時（OnDestroy）は、必ず時を戻す。
///        「タイトルへ」と「ゲームを終わる」は、OptionsPause に頼みを置くだけ（RiverScene と GameMain が受ける。セーブは RiverScene::OnUnload）。
///        川辺の「拠点へ戻る」（「拠点へ戻る」の R2）は、同じ GameObject の CampReturn の訳を毎フレーム見て、戻れなければ灰色にし、下に訳を 1 行出す。
///        押すと確認の画面（CampReturnConfirm。川辺だけ付ける）を開き、それが開いている間と閉じたフレームは、ボタンも Esc も読まない。
///        「戻る」で戻り始めたら（OptionsPause::IsReturning）、画面を消して開いたまま待ち、CampReturn が明るくし終えたら閉じて時とマウスを戻す。
class OptionsMenu final : public Engine::Component {
public:
    /// @brief 字体と、GameMain が持つ状態を渡す（AddComponent の直後に呼ぶ）。
    /// @param font    字体（nullptr なら字は出ない。開閉とボタンは動く）
    /// @param pause   開いている間の決まり（借用。GameMain が持つ。nullptr なら開かない）
    /// @param isTitle タイトルで使うか（「タイトルへ」を出さず、時とマウスを触らない）
    /// @param keyBindings 割り当てを替える口（借用。nullptr か揃っていなければ、「キーの割り当て」を灰色にする。揃っていれば KeyBindingsPanel を付ける）
    void Setup(std::shared_ptr<Engine::Font> font, OptionsPause* pause, bool isTitle, const KeyBindingAccess* keyBindings);

    /// @brief 開く（Options の操作と、タイトルの「オプション」のボタンから。開けない時は何もしない）。
    void Open();

    /// @brief 開いているか。
    [[nodiscard]] bool IsOpen() const;

private:
    /// @brief ボタン 1 つの画面の物。
    struct ButtonView {
        Engine::GameObjectHandle m_image; ///< 地の四角（当たりもこれで見る）
        Engine::GameObjectHandle m_text;  ///< 字
    };

    void OnStart() override;
    void OnDestroy() override;
    void Update(float deltaTime) override;
    /// @brief 閉じる。
    /// @param shouldResumeCapture 開く前に固定していたら、固定し直すか（タイトルへ行く時は false）
    void Close(bool shouldResumeCapture);
    /// @brief 押したボタンの事を行う。
    void Run(OptionsCommand command);
    /// @brief マウスが上にいるボタンの番号（無ければ nullopt）。
    [[nodiscard]] std::optional<std::size_t> FindHoveredButton() const;
    /// @brief ボタンの色を、上にいるか・押せるかで塗る。
    void PaintButtons(std::optional<std::size_t> hovered);
    /// @brief 画面を出すか消す。
    void ShowScreen(bool isVisible);
    /// @brief 「拠点へ戻る」を、今戻れるかで押せる・灰色にし、訳の行を替える（川辺だけ）。
    void RefreshReturnButton();
    /// @brief 拠点へ戻っている間の 1 フレーム（画面を消して待ち、戻り終えたら閉じる）。
    void UpdateReturning();

    OptionsPause* m_pause = nullptr;          ///< 借用（GameMain が持つ）
    bool m_isTitle = false;                   ///< タイトルで使うか
    std::vector<MenuButtonSpec> m_buttons;    ///< ボタンの並び
    std::vector<ButtonView> m_buttonViews;    ///< ボタンの画面の物（m_buttons と同じ順）
    std::vector<Engine::GameObjectHandle> m_screenObjects; ///< 出し消しする物（板・見出し・注・ボタン・訳の行）
    std::optional<std::size_t> m_returnButton; ///< 「拠点へ戻る」の番号（川辺だけ）
    Engine::GameObjectHandle m_reasonText;     ///< 「拠点へ戻る」の下の訳の行
    bool m_isScreenShown = false;              ///< 画面を出しているか
    Engine::InputActionId m_optionsAction;    ///< 操作 Options（Esc）
    Engine::InputActionId m_backAction;       ///< 操作 MenuBack（Esc）
    Engine::InputActionId m_clickAction;      ///< 操作 MenuClick（左ボタン）
};
