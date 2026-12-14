#include "Game/Ui/CampReturnConfirm.h"

#include <string>

#include "Engine/Platform/Input.h"
#include "Engine/Platform/Time.h"
#include "Engine/Scene/Components/UiImage.h"
#include "Engine/Scene/Components/UiText.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/Camp/CampReturn.h"
#include "Game/GameActions.h"
#include "Game/GameUi.h"
#include "Game/Ui/OptionsPause.h"

namespace {
    // 置き場所（基準の解像度 1280 × 720 の画素。画面の真ん中から。y は上向き）と色。オプションの板（層の中の順 30〜32）とキーの割り当て（40〜43）より上に描く
    constexpr float kWindowWidth = 620.0f;
    constexpr float kWindowHeight = 250.0f;
    constexpr float kWindowY = -40.0f;   ///< 板の真ん中（オプションの「拠点へ戻る」より下に寄せる）
    constexpr float kTitleY = 40.0f;     ///< 見出し
    constexpr float kBodyY = -4.0f;      ///< 本文の 1 行目（2 行目は kBodyStride だけ下）
    constexpr float kBodyStride = 30.0f;
    constexpr float kButtonY = -120.0f;  ///< ボタン（オプションの「拠点へ戻る」のボタンの範囲 y ≒ -22〜26 と重ならない）
    constexpr float kButtonSpacing = 130.0f; ///< ボタンの真ん中の x（やめるは左、戻るは右）
    constexpr Engine::Vector2 kButtonSize(200.0f, 44.0f);

    constexpr float kTitleFontSize = 26.0f;
    constexpr float kBodyFontSize = 18.0f;
    constexpr float kButtonFontSize = 22.0f;

    const Engine::Vector4 kBackdropColor(0.0f, 0.0f, 0.0f, 0.5f);
    const Engine::Vector4 kWindowColor(0.05f, 0.06f, 0.09f, 0.97f);
    const Engine::Vector4 kButtonColor(0.16f, 0.19f, 0.25f, 0.95f);
    const Engine::Vector4 kButtonHoverColor(0.30f, 0.38f, 0.52f, 1.0f);
    const Engine::Vector4 kTextColor(1.0f, 1.0f, 1.0f, 1.0f);
    const Engine::Vector4 kMutedColor(0.75f, 0.77f, 0.80f, 1.0f);

    constexpr std::uint16_t kBackdropOrder = 50;
    constexpr std::uint16_t kWindowOrder = 51;
    constexpr std::uint16_t kButtonOrder = 52;
    constexpr std::uint16_t kTextOrder = 53;

    /// @brief 画面の真ん中を基準に、色だけの四角を足す。
    Engine::GameObjectHandle CreateImage(Engine::Scene& scene, const std::string& name, const Engine::Vector2& position, const Engine::Vector2& size,
        const Engine::Vector4& color, std::uint16_t order) {
        Engine::GameObject& object = scene.CreateObject(name);
        Engine::UiImage& image = object.AddComponent<Engine::UiImage>();
        image.SetAnchors(Engine::Vector2(0.5f, 0.5f), Engine::Vector2(0.5f, 0.5f));
        image.SetPivot(Engine::Vector2(0.5f, 0.5f));
        image.SetAnchoredPosition(position);
        image.SetSizeDelta(size);
        image.SetColor(color);
        image.SetOrderInLayer(order);
        return object.GetHandle();
    }

    /// @brief 字だけの物を足す。
    Engine::GameObjectHandle CreateText(Engine::Scene& scene, const std::string& name, const std::shared_ptr<Engine::Font>& font, const Engine::Vector2& position,
        const Engine::Vector2& size, float fontSize, const wchar_t* text, const Engine::Vector4& color) {
        Engine::GameObject& object = scene.CreateObject(name);
        Engine::UiText& ui = GameUi::AddCenteredText(object, font, position, size, fontSize);
        ui.SetText(text);
        ui.SetColor(color);
        ui.SetOrderInLayer(kTextOrder);
        return object.GetHandle();
    }
} // namespace

void CampReturnConfirm::Setup(std::shared_ptr<Engine::Font> font, OptionsPause* pause) {
    m_pause = pause;
    Engine::Scene& scene = GetScene();
    m_screenObjects.push_back(CreateImage(scene, "CampReturnBackdrop", Engine::Vector2(0.0f, 0.0f), Engine::Vector2(1280.0f, 720.0f), kBackdropColor, kBackdropOrder));
    m_screenObjects.push_back(
        CreateImage(scene, "CampReturnWindow", Engine::Vector2(0.0f, kWindowY), Engine::Vector2(kWindowWidth, kWindowHeight), kWindowColor, kWindowOrder));
    const Engine::Vector2 lineSize(kWindowWidth - 40.0f, 32.0f);
    m_screenObjects.push_back(CreateText(scene, "CampReturnTitle", font, Engine::Vector2(0.0f, kTitleY), Engine::Vector2(kWindowWidth - 40.0f, 38.0f), kTitleFontSize,
        L"拠点へ戻りますか？", kTextColor));
    m_screenObjects.push_back(CreateText(scene, "CampReturnBody0", font, Engine::Vector2(0.0f, kBodyY), lineSize, kBodyFontSize,
        L"持ち物・釣った魚・時刻はそのままです。糸は上げます。", kMutedColor));
    m_screenObjects.push_back(CreateText(scene, "CampReturnBody1", font, Engine::Vector2(0.0f, kBodyY - kBodyStride), lineSize, kBodyFontSize,
        L"前の場所へは戻れません。", kMutedColor));
    const auto createButton = [&](const std::string& name, float x, const wchar_t* label) {
        const Engine::Vector2 position(x, kButtonY);
        Button button{ CreateImage(scene, name, position, kButtonSize, kButtonColor, kButtonOrder),
            CreateText(scene, name + "Text", font, position, kButtonSize, kButtonFontSize, label, kTextColor) };
        m_screenObjects.push_back(button.m_image);
        m_screenObjects.push_back(button.m_text);
        return button;
    };
    m_cancelButton = createButton("CampReturnCancel", -kButtonSpacing, L"やめる");
    m_acceptButton = createButton("CampReturnAccept", kButtonSpacing, L"戻る");
    ShowScreen(false);
}

void CampReturnConfirm::OnStart() {
    const Engine::InputActions& actions = GetInputActions();
    m_clickAction = GameActions::Find(actions, GameActions::kMenuClick);
    m_backAction = GameActions::Find(actions, GameActions::kMenuBack);
    m_optionsAction = GameActions::Find(actions, GameActions::kOptions);
}

void CampReturnConfirm::OnDestroy() { m_isOpen = false; }

bool CampReturnConfirm::IsBlockingInput() const {
    return m_isOpen || (m_closedFrame.has_value() && *m_closedFrame == Engine::Time::GetFrameCount());
}

void CampReturnConfirm::Open() {
    if (m_isOpen) {
        return;
    }
    m_isOpen = true;
    m_openedFrame = Engine::Time::GetFrameCount();
    ShowScreen(true);
    PaintButtons(FindHovered());
}

void CampReturnConfirm::Close() {
    if (!m_isOpen) {
        return;
    }
    m_isOpen = false;
    m_closedFrame = Engine::Time::GetFrameCount();
    ShowScreen(false);
}

void CampReturnConfirm::Update([[maybe_unused]] float deltaTime) {
    if (!m_isOpen) {
        return;
    }
    const Engine::InputActions& actions = GetInputActions();
    const ConfirmButton hovered = FindHovered();
    PaintButtons(hovered);
    const ConfirmChoice choice = MenuButtons::DecideConfirm(m_openedFrame == Engine::Time::GetFrameCount(), actions.IsPressed(m_optionsAction),
        actions.IsPressed(m_backAction), actions.IsPressed(m_clickAction), hovered);
    switch (choice) {
    case ConfirmChoice::Cancel:
        Close();
        break;
    case ConfirmChoice::Accept:
        Close();
        // 戻れなくなっていれば（ふつうは無い。時は止まっている）、何もせずにオプションへ戻る。灰色の訳はオプションが出す
        if (CampReturn* const campReturn = GetGameObject().FindComponent<CampReturn>(); campReturn != nullptr && m_pause != nullptr) {
            static_cast<void>(campReturn->Begin(*m_pause));
        }
        break;
    case ConfirmChoice::None:
        break;
    }
}

ConfirmButton CampReturnConfirm::FindHovered() const {
    const Engine::Vector2 mouse = GetServices().GetInput().GetMousePosition();
    const auto isOver = [&](const Button& button) {
        const Engine::GameObject* const object = GetScene().Resolve(button.m_image);
        const Engine::UiImage* const image = object != nullptr && object->IsActive() ? object->FindComponent<Engine::UiImage>() : nullptr;
        return image != nullptr && image->IsScreenPointInside(mouse);
    };
    if (isOver(m_cancelButton)) {
        return ConfirmButton::Cancel;
    }
    if (isOver(m_acceptButton)) {
        return ConfirmButton::Accept;
    }
    return ConfirmButton::None;
}

void CampReturnConfirm::PaintButtons(ConfirmButton hovered) {
    const auto paint = [&](const Button& button, bool isHovered) {
        if (Engine::GameObject* const object = GetScene().Resolve(button.m_image)) {
            if (Engine::UiImage* const image = object->FindComponent<Engine::UiImage>()) {
                image->SetColor(isHovered ? kButtonHoverColor : kButtonColor);
            }
        }
    };
    paint(m_cancelButton, hovered == ConfirmButton::Cancel);
    paint(m_acceptButton, hovered == ConfirmButton::Accept);
}

void CampReturnConfirm::ShowScreen(bool isVisible) {
    for (const Engine::GameObjectHandle handle : m_screenObjects) {
        if (Engine::GameObject* const object = GetScene().Resolve(handle)) {
            object->SetActive(isVisible);
        }
    }
}
