#include "Game/Ui/KeyBindingsPanel.h"

#include <algorithm>
#include <string>
#include <utility>

#include "Engine/Platform/Input.h"
#include "Engine/Platform/InputBindingStore.h"
#include "Engine/Platform/Time.h"
#include "Engine/Scene/Components/UiImage.h"
#include "Engine/Scene/Components/UiText.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/GameActions.h"
#include "Game/GameInput.h"
#include "Game/GameUi.h"
#include "Game/Ui/BindingNames.h"

namespace {
    // ---- 置き場所（基準の解像度 1280 × 720 の画素。画面の真ん中から。y は上向き）と色。オプションの板（層の中の順 30〜32）より上に描く ----
    constexpr float kWindowWidth = 860.0f;
    constexpr float kWindowHeight = 600.0f;
    constexpr float kTitleY = 262.0f;
    constexpr float kTabY = 218.0f;
    constexpr float kTabSpacing = 190.0f;
    constexpr Engine::Vector2 kTabSize(180.0f, 34.0f);
    constexpr float kFirstRowY = 170.0f; ///< 1 行目の真ん中
    constexpr float kRowStride = 38.0f;  ///< 行の間隔
    constexpr float kLabelCenterX = -235.0f;
    constexpr float kLabelWidth = 330.0f;
    constexpr float kSlotCenterX = 40.0f; ///< 主の札の真ん中（副は kSlotSpacing だけ右）
    constexpr float kSlotSpacing = 195.0f;
    constexpr Engine::Vector2 kSlotSize(180.0f, 30.0f);
    constexpr float kWarningCenterX = 365.0f;
    constexpr float kWarningWidth = 110.0f;
    constexpr float kStatusY = -205.0f;
    constexpr float kBottomButtonY = -256.0f;
    constexpr float kBottomButtonSpacing = 150.0f;
    constexpr Engine::Vector2 kBottomButtonSize(240.0f, 44.0f);

    constexpr float kTitleFontSize = 28.0f;
    constexpr float kTabFontSize = 18.0f;
    constexpr float kRowFontSize = 18.0f;
    constexpr float kSlotFontSize = 17.0f;
    constexpr float kStatusFontSize = 16.0f;
    constexpr float kButtonFontSize = 20.0f;

    const Engine::Vector4 kBackdropColor(0.0f, 0.0f, 0.0f, 0.6f);
    const Engine::Vector4 kWindowColor(0.05f, 0.06f, 0.09f, 0.96f);
    const Engine::Vector4 kButtonColor(0.16f, 0.19f, 0.25f, 0.95f);
    const Engine::Vector4 kButtonHoverColor(0.30f, 0.38f, 0.52f, 1.0f);
    const Engine::Vector4 kSelectedColor(0.42f, 0.36f, 0.20f, 1.0f); ///< 選んでいる頁と、聞いている札
    const Engine::Vector4 kTextColor(1.0f, 1.0f, 1.0f, 1.0f);
    const Engine::Vector4 kMutedColor(0.65f, 0.67f, 0.70f, 1.0f);
    const Engine::Vector4 kWarningColor(1.0f, 0.45f, 0.38f, 1.0f);

    constexpr std::uint16_t kBackdropOrder = 40;
    constexpr std::uint16_t kWindowOrder = 41;
    constexpr std::uint16_t kButtonOrder = 42;
    constexpr std::uint16_t kTextOrder = 43;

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

    /// @brief 字だけの物を足す。
    Engine::GameObjectHandle CreateText(Engine::Scene& scene, const std::string& name, const std::shared_ptr<Engine::Font>& font, const Engine::Vector2& position,
        const Engine::Vector2& size, float fontSize, const wchar_t* text, bool isLeftAligned) {
        Engine::GameObject& object = scene.CreateObject(name);
        Engine::UiText& ui = GameUi::AddCenteredText(object, font, position, size, fontSize);
        if (isLeftAligned) {
            ui.SetHorizontalAlignment(Engine::UiTextHorizontalAlignment::Left);
        }
        ui.SetText(text);
        ui.SetColor(kTextColor);
        ui.SetOrderInLayer(kTextOrder);
        return object.GetHandle();
    }

    /// @brief 字を替える（物が無ければ何もしない）。
    void SetText(Engine::Scene& scene, Engine::GameObjectHandle handle, std::wstring text, const Engine::Vector4& color) {
        if (Engine::GameObject* const object = scene.Resolve(handle)) {
            if (Engine::UiText* const ui = object->FindComponent<Engine::UiText>()) {
                ui->SetText(std::move(text));
                ui->SetColor(color);
            }
        }
    }

    /// @brief 四角の色を替える（物が無ければ何もしない）。
    void SetImageColor(Engine::Scene& scene, Engine::GameObjectHandle handle, const Engine::Vector4& color) {
        if (Engine::GameObject* const object = scene.Resolve(handle)) {
            if (Engine::UiImage* const ui = object->FindComponent<Engine::UiImage>()) {
                ui->SetColor(color);
            }
        }
    }

    /// @brief 出すか消す（物が無ければ何もしない）。
    void SetActive(Engine::Scene& scene, Engine::GameObjectHandle handle, bool isActive) {
        if (Engine::GameObject* const object = scene.Resolve(handle)) {
            object->SetActive(isActive);
        }
    }
} // namespace

void KeyBindingsPanel::Setup(std::shared_ptr<Engine::Font> font, const KeyBindingAccess& access) {
    m_access = access;
    if (!m_access.IsReady()) {
        return;
    }
    m_rebinder = std::make_unique<Engine::InputRebinder>(*m_access.m_actions, *m_access.m_rules);
    Engine::Scene& scene = GetScene();

    Engine::GameObject& backdrop = scene.CreateObject("KeysBackdrop");
    AddCenteredImage(backdrop, Engine::Vector2(0.0f, 0.0f), Engine::Vector2(1280.0f, 720.0f), kBackdropColor, kBackdropOrder);
    m_frameObjects.push_back(backdrop.GetHandle());
    Engine::GameObject& window = scene.CreateObject("KeysWindow");
    AddCenteredImage(window, Engine::Vector2(0.0f, 0.0f), Engine::Vector2(kWindowWidth, kWindowHeight), kWindowColor, kWindowOrder);
    m_frameObjects.push_back(window.GetHandle());
    m_frameObjects.push_back(
        CreateText(scene, "KeysTitle", font, Engine::Vector2(0.0f, kTitleY), Engine::Vector2(kWindowWidth - 40.0f, 40.0f), kTitleFontSize, L"キーの割り当て", false));

    const auto createButton = [&](const std::string& name, const Engine::Vector2& position, const Engine::Vector2& size, const wchar_t* label, float fontSize) {
        Engine::GameObject& image = scene.CreateObject(name);
        AddCenteredImage(image, position, size, kButtonColor, kButtonOrder);
        return Button{ image.GetHandle(), CreateText(scene, name + "Text", font, position, size, fontSize, label, false) };
    };

    const std::span<const wchar_t* const> pages = GameInput::GetBindingPageLabels();
    const float middleTab = static_cast<float>(pages.size() - 1) * 0.5f;
    for (std::size_t page = 0; page < pages.size(); ++page) {
        const Engine::Vector2 position((static_cast<float>(page) - middleTab) * kTabSpacing, kTabY);
        m_tabs.push_back(createButton("KeysTab" + std::to_string(page), position, kTabSize, pages[page], kTabFontSize));
    }

    // 行（頁ごとに上から。登録の無い操作の行は作らない）
    std::vector<std::size_t> rowsInPage(pages.size(), 0);
    const std::span<const KeyBindingRow> definitions = GameInput::GetBindingRows();
    for (std::size_t index = 0; index < definitions.size(); ++index) {
        const KeyBindingRow& definition = definitions[index];
        const std::optional<Engine::InputActionId> action = m_access.m_actions->FindAction(definition.m_action);
        if (!action.has_value() || definition.m_page >= pages.size()) {
            continue;
        }
        Row row;
        row.m_definition = index;
        row.m_action = *action;
        const float y = kFirstRowY - kRowStride * static_cast<float>(rowsInPage[definition.m_page]++);
        const std::string name = "KeysRow" + std::to_string(index);
        row.m_label =
            CreateText(scene, name + "Label", font, Engine::Vector2(kLabelCenterX, y), Engine::Vector2(kLabelWidth, kRowStride), kRowFontSize, definition.m_label, true);
        for (std::size_t slot = 0; slot < row.m_slots.size(); ++slot) {
            const Engine::Vector2 position(kSlotCenterX + kSlotSpacing * static_cast<float>(slot), y);
            row.m_slots[slot] = createButton(name + "Slot" + std::to_string(slot), position, kSlotSize, L"", kSlotFontSize);
        }
        row.m_warning =
            CreateText(scene, name + "Warning", font, Engine::Vector2(kWarningCenterX, y), Engine::Vector2(kWarningWidth, kRowStride), kSlotFontSize, L"", false);
        m_rows.push_back(row);
    }

    m_status = CreateText(scene, "KeysStatus", font, Engine::Vector2(0.0f, kStatusY), Engine::Vector2(kWindowWidth - 40.0f, 28.0f), kStatusFontSize, L"", false);
    m_frameObjects.push_back(m_status);
    m_resetButton = createButton("KeysReset", Engine::Vector2(-kBottomButtonSpacing, kBottomButtonY), kBottomButtonSize, L"既定に戻す", kButtonFontSize);
    m_closeButton = createButton("KeysClose", Engine::Vector2(kBottomButtonSpacing, kBottomButtonY), kBottomButtonSize, L"閉じる", kButtonFontSize);
    ShowScreen(false);
}

void KeyBindingsPanel::OnStart() {
    const Engine::InputActions& actions = GetInputActions();
    m_clickAction = GameActions::Find(actions, GameActions::kMenuClick);
    m_removeAction = GameActions::Find(actions, GameActions::kMenuRemove);
    m_backAction = GameActions::Find(actions, GameActions::kMenuBack);
    m_optionsAction = GameActions::Find(actions, GameActions::kOptions);
}

void KeyBindingsPanel::OnDestroy() {
    // 開いたまま場面が下りる時も（ふつうは無い。閉じないと「ゲームを終わる」を押せない）、聞くのをやめて書く
    if (m_rebinder != nullptr) {
        m_rebinder->Cancel();
        if (m_isOpen) {
            static_cast<void>(m_access.m_store->TrySave());
        }
        m_rebinder.reset();
    }
    m_isOpen = false;
}

bool KeyBindingsPanel::IsBlockingInput() const {
    return m_isOpen || (m_closedFrame.has_value() && *m_closedFrame == Engine::Time::GetFrameCount());
}

void KeyBindingsPanel::Open() {
    if (m_rebinder == nullptr || m_isOpen) {
        return;
    }
    m_isOpen = true;
    m_openedFrame = Engine::Time::GetFrameCount();
    m_lastRefusal = Engine::InputBindingRefusal::None;
    ShowScreen(true);
    Refresh();
}

void KeyBindingsPanel::Close() {
    if (!m_isOpen) {
        return;
    }
    m_rebinder->Cancel();
    m_listeningRow.reset();
    m_isOpen = false;
    m_closedFrame = Engine::Time::GetFrameCount();
    ShowScreen(false);
    // 書けなければ SaveStore が Error を出す（今の割り当ては、そのまま使い続ける）
    static_cast<void>(m_access.m_store->TrySave());
}

void KeyBindingsPanel::Update([[maybe_unused]] float deltaTime) {
    if (m_rebinder == nullptr) {
        return;
    }
    // 聞いた結果を調べる（InputActions::Update の後に毎フレーム。断る物は、ここで前の割り当てに戻る）
    if (const std::optional<Engine::InputRebindResult> result = m_rebinder->Update()) {
        m_listeningRow.reset();
        if (result->m_kind == Engine::InputRebindResult::Kind::Refused) {
            m_lastRefusal = result->m_refusal;
        }
    }
    if (!m_isOpen) {
        return;
    }
    // 聞いている間は、Engine が全部の操作を「押していない」にしている。開いたフレームのクリック（オプションの「キーの割り当て」）では押さない
    if (m_rebinder->IsListening() || m_openedFrame == Engine::Time::GetFrameCount()) {
        Refresh();
        return;
    }
    const Engine::InputActions& actions = GetInputActions();
    if (actions.IsPressed(m_backAction) || actions.IsPressed(m_optionsAction)) {
        Close();
        return;
    }
    const bool isClick = actions.IsPressed(m_clickAction);
    const bool isRemove = actions.IsPressed(m_removeAction);
    if (isClick || isRemove) {
        for (std::size_t page = 0; isClick && page < m_tabs.size(); ++page) {
            if (IsOver(m_tabs[page].m_image)) {
                ShowPage(page);
                Refresh();
                return; // 頁を替えた押しを、出したばかりの札の押しにしない
            }
        }
        const std::span<const KeyBindingRow> definitions = GameInput::GetBindingRows();
        for (std::size_t index = 0; index < m_rows.size(); ++index) {
            const Row& row = m_rows[index];
            const KeyBindingRow& definition = definitions[row.m_definition];
            if (definition.m_page != m_page) {
                continue;
            }
            for (std::size_t slot = 0; slot < row.m_slots.size(); ++slot) {
                if (!IsOver(row.m_slots[slot].m_image)) {
                    continue;
                }
                m_lastRefusal = Engine::InputBindingRefusal::None;
                const std::size_t slotCount = GetSlots(row).size();
                if (isClick) {
                    // 空の札（副が無いなど）は、札の数を渡して足す（やめるか断ると消える）
                    if (m_rebinder->TryBegin(row.m_action, definition.m_part, std::min(slot, slotCount))) {
                        m_listeningRow = index;
                        m_listeningSlot = std::min(slot, slotCount);
                    }
                }
                else if (slot < slotCount) {
                    m_lastRefusal = m_rebinder->TryRemove(row.m_action, definition.m_part, slot);
                }
            }
        }
        if (isClick && IsOver(m_resetButton.m_image)) {
            m_lastRefusal = Engine::InputBindingRefusal::None;
            m_access.m_store->ResetToDefaults();
        }
        else if (isClick && IsOver(m_closeButton.m_image)) {
            Close();
            return;
        }
    }
    Refresh();
}

void KeyBindingsPanel::ShowPage(std::size_t page) {
    m_page = page;
    Engine::Scene& scene = GetScene();
    const std::span<const KeyBindingRow> definitions = GameInput::GetBindingRows();
    for (const Row& row : m_rows) {
        const bool isShown = m_isOpen && definitions[row.m_definition].m_page == page;
        SetActive(scene, row.m_label, isShown);
        SetActive(scene, row.m_warning, isShown);
        for (const Button& slot : row.m_slots) {
            SetActive(scene, slot.m_image, isShown);
            SetActive(scene, slot.m_text, isShown);
        }
    }
}

std::vector<std::size_t> KeyBindingsPanel::GetSlots(const Row& row) const {
    return m_rebinder->GetSlots(row.m_action, GameInput::GetBindingRows()[row.m_definition].m_part);
}

bool KeyBindingsPanel::IsOver(Engine::GameObjectHandle image) const {
    const Engine::GameObject* const object = GetScene().Resolve(image);
    const Engine::UiImage* const ui = object != nullptr ? object->FindComponent<Engine::UiImage>() : nullptr;
    return ui != nullptr && ui->IsScreenPointInside(GetServices().GetInput().GetMousePosition());
}

void KeyBindingsPanel::Refresh() {
    Engine::Scene& scene = GetScene();
    const Engine::InputActions& actions = *m_access.m_actions;
    const bool isListening = m_rebinder->IsListening();
    const std::span<const KeyBindingRow> definitions = GameInput::GetBindingRows();
    bool hasOverlap = false;
    bool isOptionsRowListening = false;
    for (std::size_t index = 0; index < m_rows.size(); ++index) {
        const Row& row = m_rows[index];
        const std::vector<std::size_t> slots = GetSlots(row);
        // 重なり: どの頁の行も数える（印は行の右。決まりの重なってよい組と、替えない操作は数えない）
        const bool isOverlapping = std::any_of(slots.begin(), slots.end(),
            [&](std::size_t binding) { return m_access.m_rules->HasOverlap(actions, row.m_action, binding); });
        hasOverlap = hasOverlap || isOverlapping;
        SetText(scene, row.m_warning, isOverlapping ? L"重なり" : L"", kWarningColor);
        for (std::size_t slot = 0; slot < row.m_slots.size(); ++slot) {
            const bool isTarget = isListening && m_listeningRow == index && m_listeningSlot == slot;
            isOptionsRowListening = isOptionsRowListening || (isTarget && definitions[row.m_definition].m_action == GameActions::kOptions);
            const bool hasBinding = slot < slots.size();
            std::wstring text = hasBinding ? BindingNames::ToText(actions.GetBinding(row.m_action, slots[slot])) : std::wstring(L"—");
            if (isTarget) {
                text = L"押す…";
            }
            SetText(scene, row.m_slots[slot].m_text, std::move(text), hasBinding || isTarget ? kTextColor : kMutedColor);
            const bool isHover = !isListening && IsOver(row.m_slots[slot].m_image);
            SetImageColor(scene, row.m_slots[slot].m_image, isTarget ? kSelectedColor : (isHover ? kButtonHoverColor : kButtonColor));
        }
    }
    for (std::size_t page = 0; page < m_tabs.size(); ++page) {
        SetImageColor(scene, m_tabs[page].m_image, page == m_page ? kSelectedColor : (IsOver(m_tabs[page].m_image) ? kButtonHoverColor : kButtonColor));
    }
    for (const Button* const button : { &m_resetButton, &m_closeButton }) {
        SetImageColor(scene, button->m_image, !isListening && IsOver(button->m_image) ? kButtonHoverColor : kButtonColor);
    }

    std::wstring status = L"札を押すと、次に押したキーかマウスのボタンにする。右クリックで、その札を消す";
    Engine::Vector4 color = kMutedColor;
    if (isOptionsRowListening) {
        status = L"オプションを開くキーを押す（Esc も使える。マウスのボタンでやめる）";
        color = kTextColor;
    }
    else if (isListening) {
        status = L"割り当てるキーかマウスのボタンを押す（Esc でやめる）";
        color = kTextColor;
    }
    else if (m_lastRefusal != Engine::InputBindingRefusal::None) {
        status = BindingNames::RefusalText(m_lastRefusal);
        color = kWarningColor;
    }
    else if (hasOverlap) {
        status = L"赤の「重なり」の行は、同じキーかボタンをほかの操作と分け合っている（どの頁でも数える）";
        color = kWarningColor;
    }
    SetText(scene, m_status, std::move(status), color);
}

void KeyBindingsPanel::ShowScreen(bool isVisible) {
    Engine::Scene& scene = GetScene();
    for (const Engine::GameObjectHandle handle : m_frameObjects) {
        SetActive(scene, handle, isVisible);
    }
    for (const Button& button : m_tabs) {
        SetActive(scene, button.m_image, isVisible);
        SetActive(scene, button.m_text, isVisible);
    }
    for (const Button* const button : { &m_resetButton, &m_closeButton }) {
        SetActive(scene, button->m_image, isVisible);
        SetActive(scene, button->m_text, isVisible);
    }
    ShowPage(m_page);
}
