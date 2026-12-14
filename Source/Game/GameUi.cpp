#include "Game/GameUi.h"

#include "Engine/Scene/Components/UiText.h"
#include "Engine/Scene/GameObject.h"

namespace GameUi {
    Engine::UiText& AddCenteredText(Engine::GameObject& gameObject, const std::shared_ptr<Engine::Font>& font, const Engine::Vector2& position, const Engine::Vector2& size,
        float fontSize) {
        Engine::UiText& text = gameObject.AddComponent<Engine::UiText>();
        text.SetAnchors(Engine::Vector2(0.5f, 0.5f), Engine::Vector2(0.5f, 0.5f));
        text.SetPivot(Engine::Vector2(0.5f, 0.5f));
        text.SetAnchoredPosition(position);
        text.SetSizeDelta(size);
        text.SetHorizontalAlignment(Engine::UiTextHorizontalAlignment::Center);
        text.SetVerticalAlignment(Engine::UiTextVerticalAlignment::Middle);
        text.SetWrapEnabled(false);
        text.SetFont(font);
        text.SetFontSize(fontSize);
        return text;
    }
} // namespace GameUi
