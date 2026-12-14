#include "Engine/Platform/InputActions.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "Engine/Platform/InputNames.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 押す物の値（0 / 1）を、部分の向きに置く。
        /// @param part  部分（Whole と X は +x、Y は +y、Positive* / Negative* はその向き）
        /// @param value 0 か 1 に倍率を掛けた値
        Vector2 PlaceDigital(InputAxisPart part, float value) {
            switch (part) {
            case InputAxisPart::Whole:
            case InputAxisPart::X:
            case InputAxisPart::PositiveX:
                return Vector2(value, 0.0f);
            case InputAxisPart::NegativeX:
                return Vector2(-value, 0.0f);
            case InputAxisPart::Y:
            case InputAxisPart::PositiveY:
                return Vector2(0.0f, value);
            case InputAxisPart::NegativeY:
                return Vector2(0.0f, -value);
            }
            return Vector2::Zero();
        }

        /// @brief 1 次元の元の値を、部分で選んで置く（Whole と X は x、Y は y。Positive* / Negative* はその半分だけ。符号はそのまま）。
        Vector2 PlaceScalar(InputAxisPart part, float value) {
            switch (part) {
            case InputAxisPart::Whole:
            case InputAxisPart::X:
                return Vector2(value, 0.0f);
            case InputAxisPart::Y:
                return Vector2(0.0f, value);
            case InputAxisPart::PositiveX:
                return Vector2(std::max(value, 0.0f), 0.0f);
            case InputAxisPart::NegativeX:
                return Vector2(std::min(value, 0.0f), 0.0f);
            case InputAxisPart::PositiveY:
                return Vector2(0.0f, std::max(value, 0.0f));
            case InputAxisPart::NegativeY:
                return Vector2(0.0f, std::min(value, 0.0f));
            }
            return Vector2::Zero();
        }

        /// @brief 2 次元の元の値から、部分を選ぶ（Whole はそのまま、X と Y はその成分だけ、Positive* / Negative* はその成分の半分だけ）。
        Vector2 SelectVector(InputAxisPart part, const Vector2& value) {
            switch (part) {
            case InputAxisPart::Whole:
                return value;
            case InputAxisPart::X:
                return Vector2(value.x, 0.0f);
            case InputAxisPart::Y:
                return Vector2(0.0f, value.y);
            case InputAxisPart::PositiveX:
                return Vector2(std::max(value.x, 0.0f), 0.0f);
            case InputAxisPart::NegativeX:
                return Vector2(std::min(value.x, 0.0f), 0.0f);
            case InputAxisPart::PositiveY:
                return Vector2(0.0f, std::max(value.y, 0.0f));
            case InputAxisPart::NegativeY:
                return Vector2(0.0f, std::min(value.y, 0.0f));
            }
            return Vector2::Zero();
        }

        /// @brief Axis1D の値にする（部分で x か y の片方に置いた値を、1 つの数（x）にまとめる。もう片方は 0）。
        Vector2 CollapseTo1D(const Vector2& value) { return Vector2(value.x + value.y, 0.0f); }

        /// @brief 部分の文字（DescribeBinding 用）。
        const char* DescribePart(InputAxisPart part) {
            switch (part) {
            case InputAxisPart::Whole:
                return "";
            case InputAxisPart::X:
                return " X";
            case InputAxisPart::Y:
                return " Y";
            case InputAxisPart::PositiveX:
                return " +X";
            case InputAxisPart::NegativeX:
                return " -X";
            case InputAxisPart::PositiveY:
                return " +Y";
            case InputAxisPart::NegativeY:
                return " -Y";
            }
            return "";
        }

        /// @brief パッドの番号の文字（" (any)"、" (0)"）。
        std::string DescribeGamepadIndex(std::uint8_t gamepadIndex) {
            return gamepadIndex == InputBinding::kAnyGamepad ? std::string(" (any)") : std::format(" ({})", gamepadIndex);
        }

        /// @brief 元が 1 次元か（ホイール、トリガー）。
        bool IsScalarSource(InputSource source) {
            return source == InputSource::MouseWheel || source == InputSource::GamepadLeftTrigger || source == InputSource::GamepadRightTrigger;
        }
    } // namespace

    // ---- InputBinding ----

    InputBinding InputBinding::FromKey(Key key, InputAxisPart part) {
        return InputBinding{ .m_source = InputSource::Key, .m_code = static_cast<std::uint16_t>(key), .m_part = part };
    }

    InputBinding InputBinding::FromMouseButton(MouseButton button, InputAxisPart part) {
        return InputBinding{ .m_source = InputSource::MouseButton, .m_code = static_cast<std::uint16_t>(button), .m_part = part };
    }

    InputBinding InputBinding::FromMouseMove(float scale, InputAxisPart part) {
        return InputBinding{ .m_source = InputSource::MouseMove, .m_part = part, .m_scale = scale };
    }

    InputBinding InputBinding::FromMouseWheel(float scale, InputAxisPart part) {
        return InputBinding{ .m_source = InputSource::MouseWheel, .m_part = part, .m_scale = scale };
    }

    InputBinding InputBinding::FromGamepadButton(GamepadButton button, InputAxisPart part, std::uint8_t gamepadIndex) {
        return InputBinding{ .m_source = InputSource::GamepadButton, .m_code = static_cast<std::uint16_t>(button), .m_part = part, .m_gamepadIndex = gamepadIndex };
    }

    InputBinding InputBinding::FromGamepadStick(GamepadSide side, InputAxisPart part, std::uint8_t gamepadIndex) {
        return InputBinding{ .m_source = side == GamepadSide::Left ? InputSource::GamepadLeftStick : InputSource::GamepadRightStick, .m_part = part, .m_gamepadIndex = gamepadIndex };
    }

    InputBinding InputBinding::FromGamepadTrigger(GamepadSide side, InputAxisPart part, std::uint8_t gamepadIndex) {
        return InputBinding{ .m_source = side == GamepadSide::Left ? InputSource::GamepadLeftTrigger : InputSource::GamepadRightTrigger, .m_part = part, .m_gamepadIndex = gamepadIndex };
    }

    bool InputBinding::IsDigital() const { return m_source == InputSource::Key || m_source == InputSource::MouseButton || m_source == InputSource::GamepadButton; }

    bool InputBinding::IsGamepad() const {
        return m_source == InputSource::GamepadButton || m_source == InputSource::GamepadLeftStick || m_source == InputSource::GamepadRightStick ||
            m_source == InputSource::GamepadLeftTrigger || m_source == InputSource::GamepadRightTrigger;
    }

    std::string DescribeBinding(const InputBinding& binding) {
        std::string text;
        switch (binding.m_source) {
        case InputSource::Key: {
            const std::string_view name = ToString(static_cast<Key>(binding.m_code));
            text = name.empty() ? std::format("Key 0x{:02X}", binding.m_code) : std::string(name);
            break;
        }
        case InputSource::MouseButton: {
            const std::string_view name = ToString(static_cast<MouseButton>(binding.m_code));
            text = name.empty() ? std::format("Mouse button {}", binding.m_code) : std::format("Mouse {}", name);
            break;
        }
        case InputSource::MouseMove:
            text = "Mouse move";
            break;
        case InputSource::MouseWheel:
            text = "Mouse wheel";
            break;
        case InputSource::GamepadButton: {
            const std::string_view name = ToString(static_cast<GamepadButton>(binding.m_code));
            text = (name.empty() ? std::format("Pad button 0x{:04X}", binding.m_code) : std::format("Pad {}", name)) + DescribeGamepadIndex(binding.m_gamepadIndex);
            break;
        }
        case InputSource::GamepadLeftStick:
            text = "Left stick" + DescribeGamepadIndex(binding.m_gamepadIndex);
            break;
        case InputSource::GamepadRightStick:
            text = "Right stick" + DescribeGamepadIndex(binding.m_gamepadIndex);
            break;
        case InputSource::GamepadLeftTrigger:
            text = "Left trigger" + DescribeGamepadIndex(binding.m_gamepadIndex);
            break;
        case InputSource::GamepadRightTrigger:
            text = "Right trigger" + DescribeGamepadIndex(binding.m_gamepadIndex);
            break;
        }
        text += DescribePart(binding.m_part);
        if (binding.m_scale != 1.0f) {
            text += std::format(" x{:.2f}", binding.m_scale);
        }
        return text;
    }

    // ---- InputActions ----

    InputActions::InputActions(const Input& input) : m_input(&input) {}

    InputActionMapId InputActions::AddMap(std::string_view name) {
        if (const std::optional<InputActionMapId> found = FindMap(name)) {
            ENGINE_ASSERT(false, "An input action map with the same name is already added.");
            return *found;
        }
        m_maps.push_back(Map{ .m_name = std::string(name) });
        return InputActionMapId{ static_cast<std::uint32_t>(m_maps.size() - 1) };
    }

    InputActionId InputActions::AddAction(InputActionMapId map, std::string_view name, InputActionKind kind) {
        if (!IsMapValid(map)) {
            return InputActionId{};
        }
        if (const std::optional<InputActionId> found = FindAction(name)) {
            ENGINE_ASSERT(false, "An input action with the same name is already added.");
            return *found;
        }
        m_actions.push_back(Action{ .m_name = std::string(name), .m_kind = kind, .m_map = map });
        return InputActionId{ static_cast<std::uint32_t>(m_actions.size() - 1) };
    }

    std::size_t InputActions::AddBinding(InputActionId action, const InputBinding& binding) {
        if (!IsActionValid(action)) {
            return 0;
        }
        std::vector<InputBinding>& bindings = m_actions[action.m_index].m_bindings;
        bindings.push_back(binding);
        return bindings.size() - 1;
    }

    void InputActions::SetBinding(InputActionId action, std::size_t bindingIndex, const InputBinding& binding) {
        if (!IsActionValid(action)) {
            return;
        }
        std::vector<InputBinding>& bindings = m_actions[action.m_index].m_bindings;
        const bool isIndexValid = bindingIndex < bindings.size();
        ENGINE_ASSERT(isIndexValid, "The input binding index is out of range.");
        if (!isIndexValid) {
            return;
        }
        bindings[bindingIndex] = binding;
    }

    void InputActions::ClearBindings(InputActionId action) {
        if (!IsActionValid(action)) {
            return;
        }
        m_actions[action.m_index].m_bindings.clear();
    }

    std::optional<InputActionMapId> InputActions::FindMap(std::string_view name) const {
        for (std::size_t index = 0; index < m_maps.size(); ++index) {
            if (m_maps[index].m_name == name) {
                return InputActionMapId{ static_cast<std::uint32_t>(index) };
            }
        }
        return std::nullopt;
    }

    std::optional<InputActionId> InputActions::FindAction(std::string_view name) const {
        for (std::size_t index = 0; index < m_actions.size(); ++index) {
            if (m_actions[index].m_name == name) {
                return InputActionId{ static_cast<std::uint32_t>(index) };
            }
        }
        return std::nullopt;
    }

    void InputActions::SetMapEnabled(InputActionMapId map, bool isEnabled) {
        if (!IsMapValid(map)) {
            return;
        }
        m_maps[map.m_index].m_isEnabled = isEnabled;
    }

    bool InputActions::IsMapEnabled(InputActionMapId map) const { return IsMapValid(map) && m_maps[map.m_index].m_isEnabled; }

    bool InputActions::IsDown(InputActionId action) const { return IsKind(action, InputActionKind::Button) && m_actions[action.m_index].m_isDown; }

    bool InputActions::IsPressed(InputActionId action) const { return IsKind(action, InputActionKind::Button) && m_actions[action.m_index].m_isPressed; }

    bool InputActions::IsReleased(InputActionId action) const { return IsKind(action, InputActionKind::Button) && m_actions[action.m_index].m_isReleased; }

    float InputActions::GetAxis(InputActionId action) const { return IsKind(action, InputActionKind::Axis1D) ? m_actions[action.m_index].m_value.x : 0.0f; }

    Vector2 InputActions::GetAxis2D(InputActionId action) const { return IsKind(action, InputActionKind::Axis2D) ? m_actions[action.m_index].m_value : Vector2::Zero(); }

    std::string_view InputActions::GetMapName(InputActionMapId map) const { return IsMapValid(map) ? std::string_view(m_maps[map.m_index].m_name) : std::string_view(); }

    std::string_view InputActions::GetActionName(InputActionId action) const { return IsActionValid(action) ? std::string_view(m_actions[action.m_index].m_name) : std::string_view(); }

    InputActionKind InputActions::GetActionKind(InputActionId action) const { return IsActionValid(action) ? m_actions[action.m_index].m_kind : InputActionKind::Button; }

    InputActionMapId InputActions::GetActionMap(InputActionId action) const { return IsActionValid(action) ? m_actions[action.m_index].m_map : InputActionMapId{}; }

    std::size_t InputActions::GetBindingCount(InputActionId action) const { return IsActionValid(action) ? m_actions[action.m_index].m_bindings.size() : 0; }

    InputBinding InputActions::GetBinding(InputActionId action, std::size_t bindingIndex) const {
        if (!IsActionValid(action)) {
            return InputBinding{};
        }
        const std::vector<InputBinding>& bindings = m_actions[action.m_index].m_bindings;
        const bool isIndexValid = bindingIndex < bindings.size();
        ENGINE_ASSERT(isIndexValid, "The input binding index is out of range.");
        return isIndexValid ? bindings[bindingIndex] : InputBinding{};
    }

    void InputActions::Update() {
        // 聞いている間は、聞いた押しで操作が動かないように、全部の操作を押していない・0 にする（聞き終えたフレームも）
        const bool isListening = m_listening.has_value();
        if (isListening) {
            TakeListenedBinding();
        }
        for (Action& action : m_actions) {
            // 元は組の有効・無効によらず読む（押す物でない元の「押す点を越えた」は前の値との比べなので、無効の間も前の値を進める）
            const Reading reading = ReadBindings(action);
            const bool isEnabled = !isListening && m_maps[action.m_map.m_index].m_isEnabled;
            const bool isAnalogPress = reading.m_isAnalogDown && !action.m_wasAnalogDown;
            action.m_wasAnalogDown = reading.m_isAnalogDown;

            // 押されたは、新しい押し（元の「このフレームで押された」か、押す物でない元が押す点を越えた）があり、前の Update で押していなかったとき
            // （2 本の割り当てを同時に押しても 1 回）。押したまま組を有効に戻したとき・取られている印が外れたとき・聞き終えた次のフレームは、
            // 押しているが押されたにはならない（メニューを閉じたボタンや、取り消しの Esc で、そのまま次の操作が動かないように）。
            // 1 フレームの中のタップ（押して離す）は押された・離されたの両方、1 フレームの中で離して押し直したときは、Input と同じく 3 つとも true
            const bool wasDown = action.m_isDown;
            const bool isDown = isEnabled && (reading.m_isDigitalDown || reading.m_isAnalogDown);
            const bool isFreshPress = isEnabled && (reading.m_anyPressed || isAnalogPress);
            const bool isRepressed = isEnabled && reading.m_anyRepressed;
            action.m_isDown = isDown;
            action.m_isPressed = (!wasDown && isFreshPress) || isRepressed;
            action.m_isReleased = (!isDown && (wasDown || isFreshPress)) || isRepressed;
            if (!isEnabled) {
                action.m_value = Vector2::Zero();
                continue;
            }
            // 押す物の複合は、操作の中で足してから収める（WASD の斜めは長さ 1）。スティック・トリガー・マウスの動き・ホイールは収めない
            Vector2 digital = reading.m_digital;
            if (action.m_kind == InputActionKind::Axis1D) {
                digital.x = std::clamp(digital.x, -1.0f, 1.0f);
                digital.y = 0.0f;
            }
            else if (action.m_kind == InputActionKind::Axis2D && digital.LengthSquared() > 1.0f) {
                digital = digital.Normalized();
            }
            action.m_value = digital + reading.m_analog;
        }
    }

    void InputActions::ListenForNextBinding(InputActionId action, std::size_t bindingIndex, std::optional<Key> cancelKey) {
        if (!IsActionValid(action)) {
            return;
        }
        const bool isIndexValid = bindingIndex < m_actions[action.m_index].m_bindings.size();
        ENGINE_ASSERT(isIndexValid, "The input binding index is out of range.");
        if (!isIndexValid) {
            return;
        }
        m_listening = Listening{ .m_action = action, .m_bindingIndex = bindingIndex, .m_cancelKey = cancelKey };
    }

    bool InputActions::IsMapValid(InputActionMapId map) const {
        const bool isValid = map.m_index < m_maps.size();
        ENGINE_ASSERT(isValid, "The input action map id is invalid.");
        return isValid;
    }

    bool InputActions::IsActionValid(InputActionId action) const {
        const bool isValid = action.m_index < m_actions.size();
        ENGINE_ASSERT(isValid, "The input action id is invalid.");
        return isValid;
    }

    bool InputActions::IsKind(InputActionId action, InputActionKind kind) const {
        if (!IsActionValid(action)) {
            return false;
        }
        const bool isKind = m_actions[action.m_index].m_kind == kind;
        ENGINE_ASSERT(isKind, "The input action is read with a query of another kind (IsDown / IsPressed / IsReleased are for Button, GetAxis for Axis1D, GetAxis2D for Axis2D).");
        return isKind;
    }

    InputActions::Reading InputActions::ReadBindings(const Action& action) const {
        Reading reading;
        for (const InputBinding& binding : action.m_bindings) {
            if (binding.IsDigital()) {
                ReadDigitalBinding(binding, action.m_kind, reading);
            }
            else {
                ReadAnalogBinding(binding, action.m_kind, reading);
            }
        }
        return reading;
    }

    void InputActions::ReadDigitalBinding(const InputBinding& binding, InputActionKind kind, Reading& reading) const {
        bool isDown = false;
        bool isPressed = false;
        bool isRepressed = false; // このフレームで離されて押し直された（押している・押された・離されたが全部 true。元ごとに見る）
        const auto add = [&isDown, &isPressed, &isRepressed](bool down, bool pressed, bool released) {
            isDown = isDown || down;
            isPressed = isPressed || pressed;
            isRepressed = isRepressed || (down && pressed && released);
        };
        switch (binding.m_source) {
        case InputSource::Key: {
            const Key key = static_cast<Key>(binding.m_code);
            add(m_input->IsKeyDown(key), m_input->IsKeyPressed(key), m_input->IsKeyReleased(key));
            break;
        }
        case InputSource::MouseButton: {
            const MouseButton button = static_cast<MouseButton>(binding.m_code);
            add(m_input->IsMouseDown(button), m_input->IsMousePressed(button), m_input->IsMouseReleased(button));
            break;
        }
        case InputSource::GamepadButton: {
            const GamepadButton button = static_cast<GamepadButton>(binding.m_code);
            // どれでも: つながっている全部のパッドの OR（押し直しはパッドごとに見る）。番号が範囲の外の割り当ては読まない
            const bool isAny = binding.m_gamepadIndex == InputBinding::kAnyGamepad;
            for (std::size_t index = 0; index < Input::kGamepadCount; ++index) {
                if (isAny || index == static_cast<std::size_t>(binding.m_gamepadIndex)) {
                    add(m_input->IsGamepadButtonDown(index, button), m_input->IsGamepadButtonPressed(index, button), m_input->IsGamepadButtonReleased(index, button));
                }
            }
            break;
        }
        default:
            break;
        }
        if (kind == InputActionKind::Button) {
            reading.m_isDigitalDown = reading.m_isDigitalDown || isDown;
            reading.m_anyPressed = reading.m_anyPressed || isPressed;
            reading.m_anyRepressed = reading.m_anyRepressed || isRepressed;
            return;
        }
        if (isDown) {
            Vector2 placed = PlaceDigital(binding.m_part, binding.m_scale);
            if (kind == InputActionKind::Axis1D) {
                placed = CollapseTo1D(placed);
            }
            reading.m_digital += placed;
        }
    }

    void InputActions::ReadAnalogBinding(const InputBinding& binding, InputActionKind kind, Reading& reading) const {
        Vector2 value;
        switch (binding.m_source) {
        case InputSource::MouseMove:
            value = SelectVector(binding.m_part, m_input->GetMouseDelta() * binding.m_scale);
            break;
        case InputSource::MouseWheel:
            value = PlaceScalar(binding.m_part, m_input->GetMouseWheel() * binding.m_scale);
            break;
        case InputSource::GamepadLeftStick:
        case InputSource::GamepadRightStick:
            value = SelectVector(binding.m_part, ReadGamepadVector(binding) * binding.m_scale);
            break;
        case InputSource::GamepadLeftTrigger:
        case InputSource::GamepadRightTrigger:
            value = PlaceScalar(binding.m_part, ReadGamepadTrigger(binding) * binding.m_scale);
            break;
        default:
            break;
        }
        if (kind == InputActionKind::Button) {
            // 押す物でない元を Button に割り当てたとき: 選んだ部分の大きさが kButtonPressPoint 以上で押している（押す点を越えた Update が押された。Update の中の比べ）
            reading.m_isAnalogDown = reading.m_isAnalogDown || value.Length() >= kButtonPressPoint;
            return;
        }
        if (kind == InputActionKind::Axis1D) {
            if (!IsScalarSource(binding.m_source) && binding.m_part == InputAxisPart::Whole) {
                // 2 次元の元をそのまま Axis1D に入れたときは x（X の部分と同じ）
                value.y = 0.0f;
            }
            value = CollapseTo1D(value);
        }
        reading.m_analog += value;
    }

    Vector2 InputActions::ReadGamepadVector(const InputBinding& binding) const {
        const bool isLeft = binding.m_source == InputSource::GamepadLeftStick;
        if (binding.m_gamepadIndex != InputBinding::kAnyGamepad) {
            if (static_cast<std::size_t>(binding.m_gamepadIndex) >= Input::kGamepadCount) {
                return Vector2::Zero();
            }
            return isLeft ? m_input->GetGamepadLeftStick(binding.m_gamepadIndex) : m_input->GetGamepadRightStick(binding.m_gamepadIndex);
        }
        // どれでも: 最も大きい倒し方（足すと 1 を越えるので足さない）
        Vector2 largest;
        for (std::size_t index = 0; index < Input::kGamepadCount; ++index) {
            const Vector2 value = isLeft ? m_input->GetGamepadLeftStick(index) : m_input->GetGamepadRightStick(index);
            if (value.LengthSquared() > largest.LengthSquared()) {
                largest = value;
            }
        }
        return largest;
    }

    float InputActions::ReadGamepadTrigger(const InputBinding& binding) const {
        const bool isLeft = binding.m_source == InputSource::GamepadLeftTrigger;
        if (binding.m_gamepadIndex != InputBinding::kAnyGamepad) {
            if (static_cast<std::size_t>(binding.m_gamepadIndex) >= Input::kGamepadCount) {
                return 0.0f;
            }
            return isLeft ? m_input->GetGamepadLeftTrigger(binding.m_gamepadIndex) : m_input->GetGamepadRightTrigger(binding.m_gamepadIndex);
        }
        float largest = 0.0f;
        for (std::size_t index = 0; index < Input::kGamepadCount; ++index) {
            largest = std::max(largest, isLeft ? m_input->GetGamepadLeftTrigger(index) : m_input->GetGamepadRightTrigger(index));
        }
        return largest;
    }

    void InputActions::TakeListenedBinding() {
        const Listening listening = *m_listening;
        if (listening.m_cancelKey && m_input->IsKeyPressed(*listening.m_cancelKey)) {
            m_listening.reset();
            return;
        }
        // 聞いている間に ClearBindings などで番号が無くなったら、変えずに止める
        if (!IsActionValid(listening.m_action) || listening.m_bindingIndex >= m_actions[listening.m_action.m_index].m_bindings.size()) {
            m_listening.reset();
            return;
        }
        InputBinding& binding = m_actions[listening.m_action.m_index].m_bindings[listening.m_bindingIndex];
        // 部分と倍率は前のまま。パッドの番号は、前の割り当てがパッドの物ならその番号、そうでなければ「どれでも」
        const std::uint8_t gamepadIndex = binding.IsGamepad() ? binding.m_gamepadIndex : InputBinding::kAnyGamepad;
        const auto take = [this, &binding](InputSource source, std::uint16_t code, std::uint8_t index) {
            binding.m_source = source;
            binding.m_code = code;
            binding.m_gamepadIndex = index;
            m_listening.reset();
        };
        for (const Key key : GetAllKeys()) {
            if (m_input->IsKeyPressed(key)) {
                take(InputSource::Key, static_cast<std::uint16_t>(key), InputBinding::kAnyGamepad);
                return;
            }
        }
        for (const MouseButton button : GetAllMouseButtons()) {
            if (m_input->IsMousePressed(button)) {
                take(InputSource::MouseButton, static_cast<std::uint16_t>(button), InputBinding::kAnyGamepad);
                return;
            }
        }
        for (std::size_t index = 0; index < Input::kGamepadCount; ++index) {
            for (const GamepadButton button : GetAllGamepadButtons()) {
                if (m_input->IsGamepadButtonPressed(index, button)) {
                    take(InputSource::GamepadButton, static_cast<std::uint16_t>(button), gamepadIndex);
                    return;
                }
            }
        }
    }
} // namespace Engine
