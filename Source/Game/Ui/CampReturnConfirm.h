#pragma once

#include <cstdint>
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

/// @brief 「拠点へ戻る」の確認の画面（「拠点へ戻る」の R2。計画 plan_return_camp2.md の 2 節）。
/// @note  OptionsMenu と同じ GameObject に付き（OptionsMenu::Setup が川辺だけで付ける）、オプションの「拠点へ戻る」で開く。オプションの上に重ねる。
///        「やめる」・MenuBack（Esc）・Options のどれでも、何も変えずにオプションへ戻る。「戻る」を左クリック（MenuClick）した時だけ、
///        同じ GameObject の CampReturn::Begin を呼ぶ（戻れなくなっていれば、何もせずにオプションへ戻る）。開いたフレームのクリックでは押さない。
///        ボタンは、オプションの「拠点へ戻る」と重ならない所（下）に置く（続けて 2 回押しても戻らない）。
///        開いている間と閉じたフレームは、OptionsMenu がボタンと Esc を読まない（IsBlockingInput）。
class CampReturnConfirm final : public Engine::Component {
public:
    /// @brief 字体と、オプションを開いている間の決まりを渡す（AddComponent の直後に呼ぶ）。画面の物を作る（初めは閉じている）。
    /// @param font  字体（nullptr なら字は出ない。ボタンと開閉は動く）
    /// @param pause 借用（GameMain が持つ。CampReturn::Begin に渡す）
    void Setup(std::shared_ptr<Engine::Font> font, OptionsPause* pause);

    /// @brief 開く（もう開いていれば何もしない）。
    void Open();

    /// @brief 開いているか。
    [[nodiscard]] bool IsOpen() const { return m_isOpen; }

    /// @brief オプションが操作を読まないか（開いている間と、閉じたフレーム）。
    [[nodiscard]] bool IsBlockingInput() const;

private:
    /// @brief 押せる部品 1 つ（地の四角と字）。
    struct Button final {
        Engine::GameObjectHandle m_image;
        Engine::GameObjectHandle m_text;
    };

    void OnStart() override;
    void OnDestroy() override;
    void Update(float deltaTime) override;

    /// @brief 閉じる（オプションへ戻る）。
    void Close();
    /// @brief マウスが上にいるボタン。
    [[nodiscard]] ConfirmButton FindHovered() const;
    /// @brief ボタンの色を、上にいるかで塗る。
    void PaintButtons(ConfirmButton hovered);
    /// @brief 画面を出すか消す。
    void ShowScreen(bool isVisible);

    OptionsPause* m_pause = nullptr; ///< 借用
    std::vector<Engine::GameObjectHandle> m_screenObjects; ///< 出し消しする物（幕・板・字・ボタン）
    Button m_cancelButton;
    Button m_acceptButton;
    Engine::InputActionId m_clickAction;   ///< 操作 MenuClick（左ボタン）
    Engine::InputActionId m_backAction;    ///< 操作 MenuBack（Esc）
    Engine::InputActionId m_optionsAction; ///< 操作 Options（既定は Esc。替えてよい）
    bool m_isOpen = false;
    std::uint64_t m_openedFrame = 0;              ///< 開いたフレーム
    std::optional<std::uint64_t> m_closedFrame;   ///< 閉じたフレーム
};
