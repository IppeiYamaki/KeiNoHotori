#include "Game/Ui/OptionsMenu.h"

#include <cstdint>
#include <string>
#include <utility>

#include "Engine/Platform/Input.h"
#include "Engine/Platform/Time.h"
#include "Engine/Platform/Window.h"
#include "Engine/Scene/Components/UiImage.h"
#include "Engine/Scene/Components/UiText.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Engine/Utility/Logger.h"
#include "Game/Camp/CampRest.h"
#include "Game/Camp/CampReturn.h"
#include "Game/Fishing/JournalScreen.h"
#include "Game/GameActions.h"
#include "Game/GameUi.h"
#include "Game/Player/FirstPersonWalker.h"
#include "Game/Ui/CampReturnConfirm.h"
#include "Game/Ui/KeyBindingsPanel.h"
#include "Game/Ui/OptionsPause.h"

namespace {
    // 板・見出し・注・ボタンの大きさと色（基準の解像度 1280 × 720 の画素。手帳の紙（層の中の順 20・21）より上に描く）
    constexpr float kPanelWidth = 420.0f;
    constexpr float kPanelPadding = 130.0f; // ボタンの並びの上下に足す高さ（見出しと注の分）
    const Engine::Vector4 kPanelColor(0.05f, 0.06f, 0.09f, 0.92f);
    constexpr float kHeadingFontSize = 32.0f;
    constexpr float kButtonFontSize = 24.0f;
    constexpr float kNoteFontSize = 18.0f;
    constexpr float kReasonFontSize = 16.0f;
    const Engine::Vector4 kReasonColor(0.95f, 0.78f, 0.45f, 1.0f); ///< 灰色の「拠点へ戻る」の訳
    const Engine::Vector4 kButtonColor(0.16f, 0.19f, 0.25f, 0.95f);
    const Engine::Vector4 kButtonHoverColor(0.30f, 0.38f, 0.52f, 1.0f);
    const Engine::Vector4 kButtonDisabledColor(0.12f, 0.12f, 0.13f, 0.85f);
    const Engine::Vector4 kTextColor(1.0f, 1.0f, 1.0f, 1.0f);
    const Engine::Vector4 kTextDisabledColor(0.5f, 0.5f, 0.5f, 1.0f);
    constexpr std::uint16_t kPanelOrder = 30;
    constexpr std::uint16_t kButtonOrder = 31;
    constexpr std::uint16_t kTextOrder = 32;

    /// @brief 画面の真ん中を基準に、色だけの四角を足す。
    Engine::UiImage& AddCenteredImage(Engine::GameObject& gameObject, const Engine::Vector2& position, const Engine::Vector2& size, const Engine::Vector4& color,
        std::uint16_t order) {
        Engine::UiImage& image = gameObject.AddComponent<Engine::UiImage>();
        image.SetAnchors(Engine::Vector2(0.5f, 0.5f), Engine::Vector2(0.5f, 0.5f));
        image.SetPivot(Engine::Vector2(0.5f, 0.5f));
        image.SetAnchoredPosition(position);
        image.SetSizeDelta(size);
        image.SetColor(color);
        image.SetOrderInLayer(order);
        return image;
    }
} // namespace

void OptionsMenu::Setup(std::shared_ptr<Engine::Font> font, OptionsPause* pause, bool isTitle, const KeyBindingAccess* keyBindings) {
    m_pause = pause;
    m_isTitle = isTitle;
    const bool canEditKeys = keyBindings != nullptr && keyBindings->IsReady();
    if (canEditKeys) {
        GetGameObject().AddComponent<KeyBindingsPanel>().Setup(font, *keyBindings);
    }
    if (!isTitle) {
        GetGameObject().AddComponent<CampReturnConfirm>().Setup(font, pause); // 「拠点へ戻る」の確認の画面（R2）
    }
    m_buttons = MenuButtons::BuildOptions(isTitle, canEditKeys, false); // 「拠点へ戻る」は開くたびと毎フレーム、RefreshReturnButton で決め直す
    Engine::Scene& scene = GetScene();
    const std::size_t count = m_buttons.size();
    const std::vector<float> centers = MenuButtons::ComputeCentersY(m_buttons);
    const float panelHeight = MenuButtons::ComputeListHeight(m_buttons) + kPanelPadding;

    Engine::GameObject& panel = scene.CreateObject("OptionsPanel");
    AddCenteredImage(panel, Engine::Vector2(0.0f, 0.0f), Engine::Vector2(kPanelWidth, panelHeight), kPanelColor, kPanelOrder);
    m_screenObjects.push_back(panel.GetHandle());

    Engine::GameObject& heading = scene.CreateObject("OptionsHeading");
    Engine::UiText& headingText =
        GameUi::AddCenteredText(heading, font, Engine::Vector2(0.0f, panelHeight * 0.5f - 40.0f), Engine::Vector2(kPanelWidth, 44.0f), kHeadingFontSize);
    headingText.SetText(L"オプション");
    headingText.SetOrderInLayer(kTextOrder);
    m_screenObjects.push_back(heading.GetHandle());

    if (!isTitle) {
        Engine::GameObject& note = scene.CreateObject("OptionsNote");
        Engine::UiText& noteText =
            GameUi::AddCenteredText(note, font, Engine::Vector2(0.0f, -panelHeight * 0.5f + 30.0f), Engine::Vector2(kPanelWidth, 28.0f), kNoteFontSize);
        noteText.SetText(L"開いている間は時が止まる（Esc で戻る）");
        noteText.SetColor(kTextDisabledColor);
        noteText.SetOrderInLayer(kTextOrder);
        m_screenObjects.push_back(note.GetHandle());
    }

    const float listOffsetY = -10.0f; // 見出しの分だけ、ボタンの並びを少し下げる
    for (std::size_t index = 0; index < count; ++index) {
        const MenuButtonSpec& spec = m_buttons[index];
        const Engine::Vector2 position(0.0f, centers[index] + listOffsetY);
        const Engine::Vector2 size(MenuButtons::kButtonWidth, MenuButtons::kButtonHeight);
        Engine::GameObject& image = scene.CreateObject("OptionsButton" + std::to_string(index));
        AddCenteredImage(image, position, size, spec.m_isEnabled ? kButtonColor : kButtonDisabledColor, kButtonOrder);
        Engine::GameObject& text = scene.CreateObject("OptionsButtonText" + std::to_string(index));
        Engine::UiText& label = GameUi::AddCenteredText(text, font, position, size, kButtonFontSize);
        label.SetText(spec.m_label);
        label.SetColor(spec.m_isEnabled ? kTextColor : kTextDisabledColor);
        label.SetOrderInLayer(kTextOrder);
        m_buttonViews.push_back({ image.GetHandle(), text.GetHandle() });
        m_screenObjects.push_back(image.GetHandle());
        m_screenObjects.push_back(text.GetHandle());
        if (spec.m_hasReasonLine) {
            // ボタンのすぐ下の 1 行（戻れない訳。戻れる時は空）
            const float reasonY = position.y - MenuButtons::kButtonSpacing * 0.5f - MenuButtons::kReasonLineHeight * 0.5f + 4.0f;
            Engine::GameObject& reason = scene.CreateObject("OptionsReasonText");
            Engine::UiText& reasonText =
                GameUi::AddCenteredText(reason, font, Engine::Vector2(0.0f, reasonY), Engine::Vector2(kPanelWidth - 20.0f, MenuButtons::kReasonLineHeight), kReasonFontSize);
            reasonText.SetColor(kReasonColor);
            reasonText.SetOrderInLayer(kTextOrder);
            m_reasonText = reason.GetHandle();
            m_returnButton = index;
            m_screenObjects.push_back(reason.GetHandle());
        }
    }
    ShowScreen(false);
}

bool OptionsMenu::IsOpen() const { return m_pause != nullptr && m_pause->IsOpen(); }

void OptionsMenu::OnStart() {
    const Engine::InputActions& actions = GetInputActions();
    m_optionsAction = GameActions::Find(actions, GameActions::kOptions);
    m_backAction = GameActions::Find(actions, GameActions::kMenuBack);
    m_clickAction = GameActions::Find(actions, GameActions::kMenuClick);
}

void OptionsMenu::OnDestroy() {
    // 場面が下りる（タイトルへ・終わる）時も、時の倍率を必ず戻す（Time は全部の場面で共通）。組は GameMain が次のフレームで戻す
    if (m_pause != nullptr && m_pause->ForceClose() && !m_isTitle) {
        Engine::Time::SetTimeScale(m_pause->GetSavedTimeScale());
    }
}

void OptionsMenu::Update([[maybe_unused]] float deltaTime) {
    if (m_pause == nullptr) {
        return;
    }
    // 拠点へ戻っている間は、画面を消して待つだけ（ボタンも Esc も読まない。R2）
    if (m_pause->IsReturning()) {
        UpdateReturning();
        return;
    }
    // キーの割り当ての画面と、拠点へ戻る確認の画面が開いている間と閉じたフレームは、ボタンも Esc も読まない（Esc はその画面を閉じるだけ）
    if (const KeyBindingsPanel* const panel = GetGameObject().FindComponent<KeyBindingsPanel>(); panel != nullptr && panel->IsBlockingInput()) {
        return;
    }
    if (const CampReturnConfirm* const confirm = GetGameObject().FindComponent<CampReturnConfirm>(); confirm != nullptr && confirm->IsBlockingInput()) {
        return;
    }
    const Engine::InputActions& actions = GetInputActions();
    if (m_pause->IsOpen() && !m_isScreenShown) {
        // 開いているのに板が出ていない（戻り終えた後に閉じ損ねた形。ふつうは無い）: 止めを残さないよう閉じる
        ENGINE_LOG_WARN("OptionsMenu was open without its screen. It was closed so that time does not stay stopped.");
        Close(true);
        return;
    }
    if (!m_pause->IsOpen()) {
        // 手帳を開いている時の Esc は、手帳を閉じるだけ（オプションは開かない。元の計画の「場面ごとの Esc」）
        JournalScreen* const journal = GetGameObject().FindComponent<JournalScreen>();
        const bool isJournalOpen = journal != nullptr && journal->IsOpen();
        switch (MenuButtons::DecideEscape(actions.IsPressed(m_optionsAction), actions.IsPressed(m_backAction), isJournalOpen)) {
        case EscapeAction::CloseOverlay:
            journal->Close();
            break;
        case EscapeAction::OpenOptions:
            Open();
            break;
        case EscapeAction::None:
            break;
        }
        return;
    }
    if (actions.IsPressed(m_optionsAction) || actions.IsPressed(m_backAction)) {
        Close(true);
        return;
    }
    RefreshReturnButton(); // 調べが終わった時など、開いている間にも変わる
    const std::optional<std::size_t> hovered = FindHoveredButton();
    PaintButtons(hovered);
    // 開いたフレームのクリック（タイトルの「オプション」のボタン）では、開いた画面のボタンを押さない
    if (actions.IsPressed(m_clickAction) && !m_pause->IsOpenedAt(Engine::Time::GetFrameCount())) {
        if (const std::optional<OptionsCommand> command = MenuButtons::Choose(m_buttons, hovered)) {
            Run(*command);
        }
    }
}

void OptionsMenu::Open() {
    if (m_pause == nullptr) {
        return;
    }
    const CampRest* const rest = GetGameObject().FindComponent<CampRest>();
    const bool canOpen = rest == nullptr || !rest->IsSleeping(); // 眠っている間（暗くしてから明るくなるまで）は開かない
    const bool isMouseCaptured = !m_isTitle && GetServices().GetWindow().IsMouseLocked();
    if (!m_pause->TryOpen(Engine::Time::GetFrameCount(), Engine::Time::GetTimeScale(), isMouseCaptured, canOpen)) {
        return;
    }
    if (!m_isTitle) {
        Engine::Time::SetTimeScale(0.0f);
        // 固定を外す（投げる溜めは FishingRod が、持ち物と調べるは canUseButtons が、固定が外れたのを見てやめる）
        if (FirstPersonWalker* const walker = GetGameObject().FindComponent<FirstPersonWalker>()) {
            walker->SuspendMouseCapture();
        }
        else {
            GetServices().SetMouseLocked(false);
        }
    }
    RefreshReturnButton();
    ShowScreen(true);
    PaintButtons(FindHoveredButton());
}

void OptionsMenu::Close(bool shouldResumeCapture) {
    if (!m_pause->TryClose(Engine::Time::GetFrameCount())) {
        return; // 開いたフレームには閉じない（Options と MenuBack が同じ Esc のため）
    }
    if (!m_isTitle) {
        Engine::Time::SetTimeScale(m_pause->GetSavedTimeScale());
        if (shouldResumeCapture && m_pause->WasMouseCaptured()) {
            if (FirstPersonWalker* const walker = GetGameObject().FindComponent<FirstPersonWalker>()) {
                walker->ResumeMouseCapture(); // かからない時（窓が前面でないなど）は頼みを残さず、今までどおりクリックで固定する
            }
        }
    }
    ShowScreen(false);
}

void OptionsMenu::Run(OptionsCommand command) {
    switch (command) {
    case OptionsCommand::Continue:
        Close(true);
        break;
    case OptionsCommand::KeyBindings:
        if (KeyBindingsPanel* const panel = GetGameObject().FindComponent<KeyBindingsPanel>()) {
            panel->Open(); // 開いたフレームのクリックでは、その画面の札を押さない
        }
        break;
    case OptionsCommand::ReturnToCamp:
        if (CampReturnConfirm* const confirm = GetGameObject().FindComponent<CampReturnConfirm>()) {
            confirm->Open(); // 開いたフレームのクリックでは、その画面のボタンを押さない
        }
        break;
    case OptionsCommand::BackToTitle:
        // 閉じて時を戻してから（暗くする動きは時で進む）、RiverScene に頼む（Backspace と同じ道。マウスは固定し直さない）
        Close(false);
        m_pause->RequestBackToTitle();
        break;
    case OptionsCommand::Quit:
        m_pause->RequestQuit(); // GameMain が次の OnUpdate で Application::RequestQuit を呼ぶ。時は OnDestroy で戻す
        break;
    }
}

std::optional<std::size_t> OptionsMenu::FindHoveredButton() const {
    const Engine::Vector2 mouse = GetServices().GetInput().GetMousePosition();
    for (std::size_t index = 0; index < m_buttonViews.size(); ++index) {
        if (const Engine::GameObject* const image = GetScene().Resolve(m_buttonViews[index].m_image)) {
            if (const Engine::UiImage* const ui = image->FindComponent<Engine::UiImage>(); ui != nullptr && ui->IsScreenPointInside(mouse)) {
                return index;
            }
        }
    }
    return std::nullopt;
}

void OptionsMenu::PaintButtons(std::optional<std::size_t> hovered) {
    for (std::size_t index = 0; index < m_buttonViews.size(); ++index) {
        Engine::GameObject* const image = GetScene().Resolve(m_buttonViews[index].m_image);
        Engine::UiImage* const ui = image != nullptr ? image->FindComponent<Engine::UiImage>() : nullptr;
        if (ui == nullptr) {
            continue;
        }
        const bool isEnabled = m_buttons[index].m_isEnabled;
        ui->SetColor(!isEnabled ? kButtonDisabledColor : (hovered == index ? kButtonHoverColor : kButtonColor));
    }
}

void OptionsMenu::RefreshReturnButton() {
    if (!m_returnButton.has_value()) {
        return;
    }
    const CampReturn* const campReturn = GetGameObject().FindComponent<CampReturn>();
    const CampReturnRefusal refusal = campReturn != nullptr ? campReturn->GetRefusal() : CampReturnRefusal::NoPlace; // 歩けない場面では戻れない
    const bool isEnabled = refusal == CampReturnRefusal::None;
    MenuButtonSpec& spec = m_buttons[*m_returnButton];
    if (spec.m_isEnabled != isEnabled) {
        spec.m_isEnabled = isEnabled;
        if (Engine::GameObject* const text = GetScene().Resolve(m_buttonViews[*m_returnButton].m_text)) {
            if (Engine::UiText* const label = text->FindComponent<Engine::UiText>()) {
                label->SetColor(isEnabled ? kTextColor : kTextDisabledColor);
            }
        }
    }
    if (Engine::GameObject* const reason = GetScene().Resolve(m_reasonText)) {
        if (Engine::UiText* const text = reason->FindComponent<Engine::UiText>()) {
            std::wstring line = CampReturnRules::RefusalText(refusal);
            if (text->GetText() != line) {
                text->SetText(std::move(line));
            }
        }
    }
}

void OptionsMenu::UpdateReturning() {
    if (m_isScreenShown) {
        ShowScreen(false); // 「戻る」を押した次のフレームに消す（暗くし始めた所）
    }
    const CampReturn* const campReturn = GetGameObject().FindComponent<CampReturn>();
    if (campReturn != nullptr && campReturn->IsReturning()) {
        return;
    }
    // 明るくし終えた（CampReturn が無くなった時も）: 印を下ろすのと閉じるを 1 度に行い、時とマウスを戻す
    if (m_pause->TryFinishReturning(Engine::Time::GetFrameCount())) {
        Engine::Time::SetTimeScale(m_pause->GetSavedTimeScale());
        if (m_pause->WasMouseCaptured()) {
            if (FirstPersonWalker* const walker = GetGameObject().FindComponent<FirstPersonWalker>()) {
                walker->ResumeMouseCapture();
            }
        }
    }
    ShowScreen(false);
}

void OptionsMenu::ShowScreen(bool isVisible) {
    m_isScreenShown = isVisible;
    for (const Engine::GameObjectHandle handle : m_screenObjects) {
        if (Engine::GameObject* const object = GetScene().Resolve(handle)) {
            object->SetActive(isVisible);
        }
    }
}
