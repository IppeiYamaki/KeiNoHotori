#include "Game/Ui/MenuButtons.h"

namespace MenuButtons {
    std::vector<MenuButtonSpec> BuildOptions(bool isTitle, bool canEditKeys, bool canReturnToCamp) {
        std::vector<MenuButtonSpec> buttons;
        buttons.push_back({ OptionsCommand::Continue, isTitle ? L"閉じる" : L"続ける", true, false });
        buttons.push_back({ OptionsCommand::KeyBindings, L"キーの割り当て", canEditKeys, false }); // G01a ④ の画面を開く
        if (!isTitle) {
            buttons.push_back({ OptionsCommand::ReturnToCamp, L"拠点へ戻る", canReturnToCamp, true }); // 押せない時は、下に訳を 1 行出す（「拠点へ戻る」の R2）
            buttons.push_back({ OptionsCommand::BackToTitle, L"タイトルへ", true, false });
        }
        buttons.push_back({ OptionsCommand::Quit, L"ゲームを終わる", true, false }); // 確かめは挟まない（主の答え Q2 の A。セーブは RiverScene::OnUnload）
        return buttons;
    }

    std::vector<float> ComputeCentersY(std::span<const MenuButtonSpec> buttons) {
        std::vector<float> centers;
        centers.reserve(buttons.size());
        float top = ComputeListHeight(buttons) * 0.5f; // 上の端から下へ積む
        for (const MenuButtonSpec& spec : buttons) {
            centers.push_back(top - kButtonSpacing * 0.5f);
            top -= kButtonSpacing + (spec.m_hasReasonLine ? kReasonLineHeight : 0.0f);
        }
        return centers;
    }

    float ComputeListHeight(std::span<const MenuButtonSpec> buttons) {
        float height = 0.0f;
        for (const MenuButtonSpec& spec : buttons) {
            height += kButtonSpacing + (spec.m_hasReasonLine ? kReasonLineHeight : 0.0f);
        }
        return height;
    }

    ConfirmChoice DecideConfirm(bool isOpenedFrame, bool isOptionsPressed, bool isBackPressed, bool isClickPressed, ConfirmButton hovered) {
        if (isOpenedFrame) {
            return ConfirmChoice::None; // 開いたクリック（オプションの「拠点へ戻る」）では押さない
        }
        if (isOptionsPressed || isBackPressed) {
            return ConfirmChoice::Cancel;
        }
        if (!isClickPressed) {
            return ConfirmChoice::None;
        }
        switch (hovered) {
        case ConfirmButton::Cancel:
            return ConfirmChoice::Cancel;
        case ConfirmButton::Accept:
            return ConfirmChoice::Accept;
        case ConfirmButton::None:
            break;
        }
        return ConfirmChoice::None;
    }

    float ComputeCenterY(std::size_t index, std::size_t count) {
        if (count == 0) {
            return 0.0f;
        }
        const float middle = static_cast<float>(count - 1) * 0.5f;
        return (middle - static_cast<float>(index)) * kButtonSpacing;
    }

    std::optional<OptionsCommand> Choose(std::span<const MenuButtonSpec> buttons, std::optional<std::size_t> hovered) {
        if (!hovered.has_value() || *hovered >= buttons.size() || !buttons[*hovered].m_isEnabled) {
            return std::nullopt;
        }
        return buttons[*hovered].m_command;
    }

    EscapeAction DecideEscape(bool isOptionsPressed, bool isBackPressed, bool isOverlayOpen) {
        if (isOverlayOpen) {
            return isOptionsPressed || isBackPressed ? EscapeAction::CloseOverlay : EscapeAction::None;
        }
        return isOptionsPressed ? EscapeAction::OpenOptions : EscapeAction::None;
    }
} // namespace MenuButtons
