#include "Engine/Platform/Input.h"

#include <algorithm>

#include <Windows.h>
#include <Dbt.h>
#include <Xinput.h>
#include <windowsx.h>

#include "Engine/Utility/Assert.h"

// XInput 1.4（xinput1_4.dll。Windows 8 以降にある）。使うのはこのファイルだけなので、ここでリンクする
#pragma comment(lib, "Xinput.lib")

namespace Engine {
    // Key の値が Windows の仮想キーコードと同じことを、<Windows.h> を include するこのファイルで確かめる（Input.h は Windows のヘッダーを含まない。
    // 文字のリテラルで書いた 0〜9 と A〜Z は自明なので省く）
    static_assert(static_cast<int>(Key::Backspace) == VK_BACK, "Key::Backspace must equal VK_BACK.");
    static_assert(static_cast<int>(Key::Tab) == VK_TAB, "Key::Tab must equal VK_TAB.");
    static_assert(static_cast<int>(Key::Enter) == VK_RETURN, "Key::Enter must equal VK_RETURN.");
    static_assert(static_cast<int>(Key::Shift) == VK_SHIFT, "Key::Shift must equal VK_SHIFT.");
    static_assert(static_cast<int>(Key::Ctrl) == VK_CONTROL, "Key::Ctrl must equal VK_CONTROL.");
    static_assert(static_cast<int>(Key::Alt) == VK_MENU, "Key::Alt must equal VK_MENU.");
    static_assert(static_cast<int>(Key::Pause) == VK_PAUSE, "Key::Pause must equal VK_PAUSE.");
    static_assert(static_cast<int>(Key::CapsLock) == VK_CAPITAL, "Key::CapsLock must equal VK_CAPITAL.");
    static_assert(static_cast<int>(Key::Escape) == VK_ESCAPE, "Key::Escape must equal VK_ESCAPE.");
    static_assert(static_cast<int>(Key::Space) == VK_SPACE, "Key::Space must equal VK_SPACE.");
    static_assert(static_cast<int>(Key::PageUp) == VK_PRIOR, "Key::PageUp must equal VK_PRIOR.");
    static_assert(static_cast<int>(Key::PageDown) == VK_NEXT, "Key::PageDown must equal VK_NEXT.");
    static_assert(static_cast<int>(Key::End) == VK_END, "Key::End must equal VK_END.");
    static_assert(static_cast<int>(Key::Home) == VK_HOME, "Key::Home must equal VK_HOME.");
    static_assert(static_cast<int>(Key::Left) == VK_LEFT, "Key::Left must equal VK_LEFT.");
    static_assert(static_cast<int>(Key::Up) == VK_UP, "Key::Up must equal VK_UP.");
    static_assert(static_cast<int>(Key::Right) == VK_RIGHT, "Key::Right must equal VK_RIGHT.");
    static_assert(static_cast<int>(Key::Down) == VK_DOWN, "Key::Down must equal VK_DOWN.");
    static_assert(static_cast<int>(Key::Insert) == VK_INSERT, "Key::Insert must equal VK_INSERT.");
    static_assert(static_cast<int>(Key::Delete) == VK_DELETE, "Key::Delete must equal VK_DELETE.");
    static_assert(static_cast<int>(Key::Numpad0) == VK_NUMPAD0, "Key::Numpad0 must equal VK_NUMPAD0.");
    static_assert(static_cast<int>(Key::Numpad1) == VK_NUMPAD1, "Key::Numpad1 must equal VK_NUMPAD1.");
    static_assert(static_cast<int>(Key::Numpad2) == VK_NUMPAD2, "Key::Numpad2 must equal VK_NUMPAD2.");
    static_assert(static_cast<int>(Key::Numpad3) == VK_NUMPAD3, "Key::Numpad3 must equal VK_NUMPAD3.");
    static_assert(static_cast<int>(Key::Numpad4) == VK_NUMPAD4, "Key::Numpad4 must equal VK_NUMPAD4.");
    static_assert(static_cast<int>(Key::Numpad5) == VK_NUMPAD5, "Key::Numpad5 must equal VK_NUMPAD5.");
    static_assert(static_cast<int>(Key::Numpad6) == VK_NUMPAD6, "Key::Numpad6 must equal VK_NUMPAD6.");
    static_assert(static_cast<int>(Key::Numpad7) == VK_NUMPAD7, "Key::Numpad7 must equal VK_NUMPAD7.");
    static_assert(static_cast<int>(Key::Numpad8) == VK_NUMPAD8, "Key::Numpad8 must equal VK_NUMPAD8.");
    static_assert(static_cast<int>(Key::Numpad9) == VK_NUMPAD9, "Key::Numpad9 must equal VK_NUMPAD9.");
    static_assert(static_cast<int>(Key::NumpadMultiply) == VK_MULTIPLY, "Key::NumpadMultiply must equal VK_MULTIPLY.");
    static_assert(static_cast<int>(Key::NumpadAdd) == VK_ADD, "Key::NumpadAdd must equal VK_ADD.");
    static_assert(static_cast<int>(Key::NumpadSubtract) == VK_SUBTRACT, "Key::NumpadSubtract must equal VK_SUBTRACT.");
    static_assert(static_cast<int>(Key::NumpadDecimal) == VK_DECIMAL, "Key::NumpadDecimal must equal VK_DECIMAL.");
    static_assert(static_cast<int>(Key::NumpadDivide) == VK_DIVIDE, "Key::NumpadDivide must equal VK_DIVIDE.");
    static_assert(static_cast<int>(Key::F1) == VK_F1, "Key::F1 must equal VK_F1.");
    static_assert(static_cast<int>(Key::F2) == VK_F2, "Key::F2 must equal VK_F2.");
    static_assert(static_cast<int>(Key::F3) == VK_F3, "Key::F3 must equal VK_F3.");
    static_assert(static_cast<int>(Key::F4) == VK_F4, "Key::F4 must equal VK_F4.");
    static_assert(static_cast<int>(Key::F5) == VK_F5, "Key::F5 must equal VK_F5.");
    static_assert(static_cast<int>(Key::F6) == VK_F6, "Key::F6 must equal VK_F6.");
    static_assert(static_cast<int>(Key::F7) == VK_F7, "Key::F7 must equal VK_F7.");
    static_assert(static_cast<int>(Key::F8) == VK_F8, "Key::F8 must equal VK_F8.");
    static_assert(static_cast<int>(Key::F9) == VK_F9, "Key::F9 must equal VK_F9.");
    static_assert(static_cast<int>(Key::F10) == VK_F10, "Key::F10 must equal VK_F10.");
    static_assert(static_cast<int>(Key::F11) == VK_F11, "Key::F11 must equal VK_F11.");
    static_assert(static_cast<int>(Key::F12) == VK_F12, "Key::F12 must equal VK_F12.");
    static_assert(static_cast<int>(Key::NumLock) == VK_NUMLOCK, "Key::NumLock must equal VK_NUMLOCK.");
    static_assert(static_cast<int>(Key::ScrollLock) == VK_SCROLL, "Key::ScrollLock must equal VK_SCROLL.");
    static_assert(static_cast<int>(Key::Semicolon) == VK_OEM_1, "Key::Semicolon must equal VK_OEM_1.");
    static_assert(static_cast<int>(Key::Equals) == VK_OEM_PLUS, "Key::Equals must equal VK_OEM_PLUS.");
    static_assert(static_cast<int>(Key::Comma) == VK_OEM_COMMA, "Key::Comma must equal VK_OEM_COMMA.");
    static_assert(static_cast<int>(Key::Minus) == VK_OEM_MINUS, "Key::Minus must equal VK_OEM_MINUS.");
    static_assert(static_cast<int>(Key::Period) == VK_OEM_PERIOD, "Key::Period must equal VK_OEM_PERIOD.");
    static_assert(static_cast<int>(Key::Slash) == VK_OEM_2, "Key::Slash must equal VK_OEM_2.");
    static_assert(static_cast<int>(Key::Backquote) == VK_OEM_3, "Key::Backquote must equal VK_OEM_3.");
    static_assert(static_cast<int>(Key::LeftBracket) == VK_OEM_4, "Key::LeftBracket must equal VK_OEM_4.");
    static_assert(static_cast<int>(Key::Backslash) == VK_OEM_5, "Key::Backslash must equal VK_OEM_5.");
    static_assert(static_cast<int>(Key::RightBracket) == VK_OEM_6, "Key::RightBracket must equal VK_OEM_6.");
    static_assert(static_cast<int>(Key::Quote) == VK_OEM_7, "Key::Quote must equal VK_OEM_7.");
    static_assert(static_cast<int>(Key::IntlBackslash) == VK_OEM_102, "Key::IntlBackslash must equal VK_OEM_102.");

    namespace {
        /// @brief GamepadButton の 14 個のビットの和（XInput の使っていないビット 0x0400、0x0800 を落とす）。
        constexpr std::uint16_t kGamepadButtonMask = 0xF3FF;

        /// @brief スティックの生の値を、丸い遊びを引いた倒し方にする。
        /// @param x        左右の生の値（右が正）
        /// @param y        上下の生の値（上が正）
        /// @param deadZone 遊び（0 以上 1 未満）
        /// @return 長さ 0〜1 の倒し方。遊びの中なら (0, 0)
        Vector2 ApplyStickDeadZone(std::int16_t x, std::int16_t y, float deadZone) {
            // -32768 は 32767 で割ると -1 を少し超えるので、-1 に丸める
            const Vector2 raw(std::max(static_cast<float>(x) / 32767.0f, -1.0f), std::max(static_cast<float>(y) / 32767.0f, -1.0f));
            const float length = raw.Length();
            if (length <= deadZone) {
                return Vector2::Zero();
            }
            // 向きはそのまま、遊びの外を 0〜1 に伸ばす（斜めの端は長さが 1 を超えるので 1 にする）
            const float scaledLength = std::min((length - deadZone) / (1.0f - deadZone), 1.0f);
            return raw * (scaledLength / length);
        }

        /// @brief トリガーの生の値を、遊びを引いた引き方にする。
        /// @param value    生の値（0〜255）
        /// @param deadZone 遊び（0 以上 1 未満）
        /// @return 0〜1 の引き方。遊びの中なら 0
        float ApplyTriggerDeadZone(std::uint8_t value, float deadZone) {
            const float raw = static_cast<float>(value) / 255.0f;
            if (raw <= deadZone) {
                return 0.0f;
            }
            return (raw - deadZone) / (1.0f - deadZone);
        }

        /// @brief 遊びの値が使えるか（0 以上 1 未満。NaN は使えない）。
        /// @param deadZone 調べる値
        /// @return 使えるなら true
        bool IsDeadZoneUsable(float deadZone) { return deadZone >= 0.0f && deadZone < 1.0f; }

        /// @brief ボタンを押した・離したメッセージのボタン。
        /// @param message L、R、M のボタンを押した・離したメッセージ（WM_LBUTTONDOWN など。HandleMessage の該当する case からだけ呼ぶ）
        /// @return ボタンの番号（MouseButton の値。配列の添え字）
        std::size_t ToMouseButtonIndex(unsigned int message) {
            switch (message) {
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
                return static_cast<std::size_t>(MouseButton::Left);
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
                return static_cast<std::size_t>(MouseButton::Right);
            case WM_MBUTTONDOWN:
            case WM_MBUTTONUP:
            default:
                return static_cast<std::size_t>(MouseButton::Middle);
            }
        }
    } // namespace

    void Input::NewFrame() {
        m_isPressed.fill(false);
        m_isReleased.fill(false);
        // 離されるまで渡さないキー（SuppressKeyUntilReleased）は、離されたフレームの次のここで外す（離されたフレームの IsKeyReleased も渡さないため）
        if (m_hasSuppressedKeys) {
            m_hasSuppressedKeys = false;
            for (std::size_t index = 0; index < kKeyCount; ++index) {
                m_isSuppressed[index] = m_isSuppressed[index] && m_isDown[index];
                m_isSuppressReleased[index] = m_isSuppressReleased[index] && m_isSuppressed[index];
                m_hasSuppressedKeys = m_hasSuppressedKeys || m_isSuppressed[index];
            }
        }
        m_isMousePressed.fill(false);
        m_isMouseReleased.fill(false);
        m_mouseDelta = Vector2::Zero();
        m_mouseWheel = 0.0f;
        for (GamepadState& gamepad : m_gamepads) {
            gamepad.m_pressed = 0;
            gamepad.m_released = 0;
        }
    }

    void Input::HandleMessage(unsigned int message, std::uintptr_t wParam, std::intptr_t lParam) {
        const std::size_t index = static_cast<std::size_t>(wParam) & (kKeyCount - 1);
        switch (message) {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (!m_isDown[index]) {
                // 離すまで渡さないキーを、同じフレームの中で離して押し直した: 押し直しは渡す（渡さなかった押しの「離された」は渡さない）
                if (m_isSuppressed[index] && m_isSuppressReleased[index]) {
                    m_isSuppressed[index] = false;
                    m_isSuppressReleased[index] = false;
                    m_isReleased[index] = false;
                }
                m_isPressed[index] = true;
            }
            m_isDown[index] = true;
            break;
        case WM_KEYUP:
        case WM_SYSKEYUP:
            m_isDown[index] = false;
            m_isReleased[index] = true;
            m_isSuppressReleased[index] = m_isSuppressed[index];
            break;
        case WM_KILLFOCUS:
            // フォーカスを失うと KEYUP と BUTTONUP が来ないので、押されたままにならないように消す。
            // キーは Down だけを消す。ボタンは離されたことにする（ドラッグを確実に終えられるように）。戻ったときの最初の動きは 0 にする
            m_isDown.fill(false);
            ReleaseAllMouseButtons();
            m_hasMousePosition = false;
            // パッドは、この後の読み取りから何も押していないことにする（ボタンは ApplyGamepadReading で離されたことになる）
            m_hasFocus = false;
            break;
        case WM_SETFOCUS:
            m_hasFocus = true;
            break;
        case WM_DEVICECHANGE:
            // 機器がつながったか外れた。次の UpdateGamepads で、つないでいない枠も読み直す
            if (wParam == static_cast<std::uintptr_t>(DBT_DEVNODES_CHANGED)) {
                m_needsGamepadScan = true;
            }
            break;
        case WM_CAPTURECHANGED:
            // キャプチャを失うと、窓の外で離したことが届かないので、離されたことにする
            // （Debug では ImGui が BUTTONUP の中で ReleaseCapture するので、BUTTONUP より先に来る。後の BUTTONUP では何も変わらない）
            ReleaseAllMouseButtons();
            break;
        case WM_MOUSEMOVE: {
            // 位置は符号つき（キャプチャ中の窓の外は負になる）。動きは前の位置との差（前の位置が無ければ 0）
            const Vector2 position(static_cast<float>(GET_X_LPARAM(lParam)), static_cast<float>(GET_Y_LPARAM(lParam)));
            if (m_hasMousePosition && !m_isMouseRelative) {
                m_mouseDelta += position - m_mousePosition;
            }
            m_mousePosition = position;
            m_hasMousePosition = true;
            break;
        }
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN: {
            const std::size_t button = ToMouseButtonIndex(message);
            if (!m_isMouseDown[button]) {
                m_isMousePressed[button] = true;
            }
            m_isMouseDown[button] = true;
            break;
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP: {
            const std::size_t button = ToMouseButtonIndex(message);
            if (m_isMouseDown[button]) {
                m_isMouseReleased[button] = true;
            }
            m_isMouseDown[button] = false;
            break;
        }
        case WM_MOUSEWHEEL:
            // 1 ノッチが WHEEL_DELTA（120）。奥へ回すと正。なめらかなホイールの小さな量も、そのまま割合で足す
            m_mouseWheel += static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<float>(WHEEL_DELTA);
            break;
        default:
            break;
        }
    }

    bool Input::IsKeyDown(Key key) const {
        const auto index = static_cast<std::size_t>(key);
        return !m_isCaptured && !m_isSuppressed[index] && m_isDown[index];
    }

    bool Input::IsKeyPressed(Key key) const {
        const auto index = static_cast<std::size_t>(key);
        return !m_isCaptured && !m_isSuppressed[index] && m_isPressed[index];
    }

    bool Input::IsKeyReleased(Key key) const {
        const auto index = static_cast<std::size_t>(key);
        return !m_isCaptured && !m_isSuppressed[index] && m_isReleased[index];
    }

    void Input::SuppressKeyUntilReleased(Key key) {
        m_isSuppressed[static_cast<std::size_t>(key)] = true;
        m_isSuppressReleased[static_cast<std::size_t>(key)] = false;
        m_hasSuppressedKeys = true;
    }

    void Input::SuppressDownKeysUntilReleased() {
        for (std::size_t index = 0; index < kKeyCount; ++index) {
            if (m_isDown[index]) {
                SuppressKeyUntilReleased(static_cast<Key>(index));
            }
        }
    }

    void Input::SetCaptured(bool isCaptured) { m_isCaptured = isCaptured; }

    bool Input::IsMouseDown(MouseButton button) const { return !m_isMouseCaptured && m_isMouseDown[static_cast<std::size_t>(button)]; }

    bool Input::IsMousePressed(MouseButton button) const { return !m_isMouseCaptured && m_isMousePressed[static_cast<std::size_t>(button)]; }

    bool Input::IsMouseReleased(MouseButton button) const { return !m_isMouseCaptured && m_isMouseReleased[static_cast<std::size_t>(button)]; }

    Vector2 Input::GetMouseDelta() const { return m_isMouseCaptured ? Vector2::Zero() : m_mouseDelta; }

    float Input::GetMouseWheel() const { return m_isMouseCaptured ? 0.0f : m_mouseWheel; }

    void Input::SetMouseCaptured(bool isCaptured) { m_isMouseCaptured = isCaptured; }

    void Input::SetMouseRelative(bool isRelative) {
        if (m_isMouseRelative != isRelative) {
            m_isMouseRelative = isRelative;
            m_hasMousePosition = false; // 留めた場所と元の場所の差を、動きに数えない
        }
    }

    void Input::AddRelativeMouseDelta(const Vector2& delta) {
        if (m_isMouseRelative) {
            m_mouseDelta += delta;
        }
    }

    void Input::UpdateGamepads() {
        const bool isScanning = m_needsGamepadScan;
        m_needsGamepadScan = false;
        for (std::size_t index = 0; index < kGamepadCount; ++index) {
            // つないでいない枠の XInputGetState は遅いので、つなぎ替えを受けたときだけ読む
            if (!isScanning && !m_gamepads[index].m_reading.m_isConnected) {
                continue;
            }
            XINPUT_STATE state{};
            GamepadReading reading;
            if (::XInputGetState(static_cast<DWORD>(index), &state) == ERROR_SUCCESS) {
                const XINPUT_GAMEPAD& gamepad = state.Gamepad;
                reading.m_isConnected = true;
                reading.m_buttons = static_cast<std::uint16_t>(gamepad.wButtons & kGamepadButtonMask);
                reading.m_leftX = gamepad.sThumbLX;
                reading.m_leftY = gamepad.sThumbLY;
                reading.m_rightX = gamepad.sThumbRX;
                reading.m_rightY = gamepad.sThumbRY;
                reading.m_leftTrigger = gamepad.bLeftTrigger;
                reading.m_rightTrigger = gamepad.bRightTrigger;
            }
            ApplyGamepadReading(index, reading);
        }
    }

    void Input::ApplyGamepadReading(std::size_t index, const GamepadReading& reading) {
        if (!IsGamepadIndexValid(index)) {
            return;
        }
        GamepadState& gamepad = m_gamepads[index];
        GamepadReading applied;
        if (reading.m_isConnected) {
            // フォーカスを失っている間は、つながっているが何も押していないことにする
            applied = m_hasFocus ? reading : GamepadReading{ .m_isConnected = true };
        }
        const std::uint16_t before = gamepad.m_reading.m_buttons;
        const std::uint16_t after = applied.m_buttons;
        gamepad.m_pressed |= static_cast<std::uint16_t>(after & ~before);
        gamepad.m_released |= static_cast<std::uint16_t>(before & ~after);
        gamepad.m_reading = applied;
    }

    void Input::SetGamepadDeadZones(const GamepadDeadZones& deadZones) {
        const bool isUsable = IsDeadZoneUsable(deadZones.m_leftStick) && IsDeadZoneUsable(deadZones.m_rightStick) && IsDeadZoneUsable(deadZones.m_trigger);
        ENGINE_ASSERT(isUsable, "A gamepad dead zone must be at least 0 and less than 1.");
        if (!isUsable) {
            return;
        }
        m_gamepadDeadZones = deadZones;
    }

    bool Input::IsGamepadConnected(std::size_t index) const { return IsGamepadIndexValid(index) && m_gamepads[index].m_reading.m_isConnected; }

    bool Input::IsGamepadButtonDown(std::size_t index, GamepadButton button) const {
        return IsGamepadIndexValid(index) && (m_gamepads[index].m_reading.m_buttons & static_cast<std::uint16_t>(button)) != 0;
    }

    bool Input::IsGamepadButtonPressed(std::size_t index, GamepadButton button) const {
        return IsGamepadIndexValid(index) && (m_gamepads[index].m_pressed & static_cast<std::uint16_t>(button)) != 0;
    }

    bool Input::IsGamepadButtonReleased(std::size_t index, GamepadButton button) const {
        return IsGamepadIndexValid(index) && (m_gamepads[index].m_released & static_cast<std::uint16_t>(button)) != 0;
    }

    Vector2 Input::GetGamepadLeftStick(std::size_t index) const {
        if (!IsGamepadIndexValid(index)) {
            return Vector2::Zero();
        }
        const GamepadReading& reading = m_gamepads[index].m_reading;
        return ApplyStickDeadZone(reading.m_leftX, reading.m_leftY, m_gamepadDeadZones.m_leftStick);
    }

    Vector2 Input::GetGamepadRightStick(std::size_t index) const {
        if (!IsGamepadIndexValid(index)) {
            return Vector2::Zero();
        }
        const GamepadReading& reading = m_gamepads[index].m_reading;
        return ApplyStickDeadZone(reading.m_rightX, reading.m_rightY, m_gamepadDeadZones.m_rightStick);
    }

    float Input::GetGamepadLeftTrigger(std::size_t index) const {
        return IsGamepadIndexValid(index) ? ApplyTriggerDeadZone(m_gamepads[index].m_reading.m_leftTrigger, m_gamepadDeadZones.m_trigger) : 0.0f;
    }

    float Input::GetGamepadRightTrigger(std::size_t index) const {
        return IsGamepadIndexValid(index) ? ApplyTriggerDeadZone(m_gamepads[index].m_reading.m_rightTrigger, m_gamepadDeadZones.m_trigger) : 0.0f;
    }

    void Input::ReleaseAllMouseButtons() {
        for (std::size_t button = 0; button < kMouseButtonCount; ++button) {
            if (m_isMouseDown[button]) {
                m_isMouseReleased[button] = true;
            }
            m_isMouseDown[button] = false;
        }
    }

    bool Input::IsGamepadIndexValid(std::size_t index) {
        const bool isValid = index < kGamepadCount;
        ENGINE_ASSERT(isValid, "The gamepad index is out of range.");
        return isValid;
    }
} // namespace Engine
