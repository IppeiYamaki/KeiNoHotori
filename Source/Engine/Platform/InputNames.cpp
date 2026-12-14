#include "Engine/Platform/InputNames.h"

#include <array>
#include <cstddef>

namespace Engine {
    namespace {
        /// @brief 値と名前の 1 行。
        template <class T>
        struct NameEntry {
            T m_value;
            std::string_view m_name;
        };

        /// @brief 表の値が、重ならずに小さい順に並んでいるか（表を手で足すときの誤りを、ビルドで止める）。
        template <class T, std::size_t N>
        constexpr bool IsStrictlyIncreasing(const std::array<NameEntry<T>, N>& entries) {
            for (std::size_t i = 1; i < N; ++i) {
                if (!(entries[i - 1].m_value < entries[i].m_value)) {
                    return false;
                }
            }
            return true;
        }

        /// @brief 表の値だけを取り出す（GetAll* の配列）。
        template <class T, std::size_t N>
        constexpr std::array<T, N> ExtractValues(const std::array<NameEntry<T>, N>& entries) {
            std::array<T, N> values{};
            for (std::size_t i = 0; i < N; ++i) {
                values[i] = entries[i].m_value;
            }
            return values;
        }

        template <class T, std::size_t N>
        std::string_view FindName(const std::array<NameEntry<T>, N>& entries, T value) {
            for (const NameEntry<T>& entry : entries) {
                if (entry.m_value == value) {
                    return entry.m_name;
                }
            }
            return {};
        }

        template <class T, std::size_t N>
        std::optional<T> FindValue(const std::array<NameEntry<T>, N>& entries, std::string_view name) {
            if (name.empty()) {
                return std::nullopt;
            }
            for (const NameEntry<T>& entry : entries) {
                if (entry.m_name == name) {
                    return entry.m_value;
                }
            }
            return std::nullopt;
        }

        /// @brief キーの名前の表（Input.h の Key と同じ順。Key を足したら、ここにも足す）。
        constexpr auto kKeyNames = std::to_array<NameEntry<Key>>({
            { Key::Backspace, "Backspace" },
            { Key::Tab, "Tab" },
            { Key::Enter, "Enter" },
            { Key::Shift, "Shift" },
            { Key::Ctrl, "Ctrl" },
            { Key::Alt, "Alt" },
            { Key::Pause, "Pause" },
            { Key::CapsLock, "CapsLock" },
            { Key::Escape, "Escape" },
            { Key::Space, "Space" },
            { Key::PageUp, "PageUp" },
            { Key::PageDown, "PageDown" },
            { Key::End, "End" },
            { Key::Home, "Home" },
            { Key::Left, "Left" },
            { Key::Up, "Up" },
            { Key::Right, "Right" },
            { Key::Down, "Down" },
            { Key::Insert, "Insert" },
            { Key::Delete, "Delete" },
            { Key::Digit0, "Digit0" },
            { Key::Digit1, "Digit1" },
            { Key::Digit2, "Digit2" },
            { Key::Digit3, "Digit3" },
            { Key::Digit4, "Digit4" },
            { Key::Digit5, "Digit5" },
            { Key::Digit6, "Digit6" },
            { Key::Digit7, "Digit7" },
            { Key::Digit8, "Digit8" },
            { Key::Digit9, "Digit9" },
            { Key::A, "A" },
            { Key::B, "B" },
            { Key::C, "C" },
            { Key::D, "D" },
            { Key::E, "E" },
            { Key::F, "F" },
            { Key::G, "G" },
            { Key::H, "H" },
            { Key::I, "I" },
            { Key::J, "J" },
            { Key::K, "K" },
            { Key::L, "L" },
            { Key::M, "M" },
            { Key::N, "N" },
            { Key::O, "O" },
            { Key::P, "P" },
            { Key::Q, "Q" },
            { Key::R, "R" },
            { Key::S, "S" },
            { Key::T, "T" },
            { Key::U, "U" },
            { Key::V, "V" },
            { Key::W, "W" },
            { Key::X, "X" },
            { Key::Y, "Y" },
            { Key::Z, "Z" },
            { Key::Numpad0, "Numpad0" },
            { Key::Numpad1, "Numpad1" },
            { Key::Numpad2, "Numpad2" },
            { Key::Numpad3, "Numpad3" },
            { Key::Numpad4, "Numpad4" },
            { Key::Numpad5, "Numpad5" },
            { Key::Numpad6, "Numpad6" },
            { Key::Numpad7, "Numpad7" },
            { Key::Numpad8, "Numpad8" },
            { Key::Numpad9, "Numpad9" },
            { Key::NumpadMultiply, "NumpadMultiply" },
            { Key::NumpadAdd, "NumpadAdd" },
            { Key::NumpadSubtract, "NumpadSubtract" },
            { Key::NumpadDecimal, "NumpadDecimal" },
            { Key::NumpadDivide, "NumpadDivide" },
            { Key::F1, "F1" },
            { Key::F2, "F2" },
            { Key::F3, "F3" },
            { Key::F4, "F4" },
            { Key::F5, "F5" },
            { Key::F6, "F6" },
            { Key::F7, "F7" },
            { Key::F8, "F8" },
            { Key::F9, "F9" },
            { Key::F10, "F10" },
            { Key::F11, "F11" },
            { Key::F12, "F12" },
            { Key::NumLock, "NumLock" },
            { Key::ScrollLock, "ScrollLock" },
            { Key::Semicolon, "Semicolon" },
            { Key::Equals, "Equals" },
            { Key::Comma, "Comma" },
            { Key::Minus, "Minus" },
            { Key::Period, "Period" },
            { Key::Slash, "Slash" },
            { Key::Backquote, "Backquote" },
            { Key::LeftBracket, "LeftBracket" },
            { Key::Backslash, "Backslash" },
            { Key::RightBracket, "RightBracket" },
            { Key::Quote, "Quote" },
            { Key::IntlBackslash, "IntlBackslash" },
        });
        static_assert(IsStrictlyIncreasing(kKeyNames), "The key name table must be sorted by value without duplicates.");

        /// @brief マウスのボタンの名前の表。
        constexpr auto kMouseButtonNames = std::to_array<NameEntry<MouseButton>>({
            { MouseButton::Left, "Left" },
            { MouseButton::Right, "Right" },
            { MouseButton::Middle, "Middle" },
        });
        static_assert(IsStrictlyIncreasing(kMouseButtonNames), "The mouse button name table must be sorted by value without duplicates.");

        /// @brief パッドのボタンの名前の表（XInput のビットの順）。
        constexpr auto kGamepadButtonNames = std::to_array<NameEntry<GamepadButton>>({
            { GamepadButton::DPadUp, "DPadUp" },
            { GamepadButton::DPadDown, "DPadDown" },
            { GamepadButton::DPadLeft, "DPadLeft" },
            { GamepadButton::DPadRight, "DPadRight" },
            { GamepadButton::Start, "Start" },
            { GamepadButton::Back, "Back" },
            { GamepadButton::LeftStick, "LeftStick" },
            { GamepadButton::RightStick, "RightStick" },
            { GamepadButton::LeftShoulder, "LeftShoulder" },
            { GamepadButton::RightShoulder, "RightShoulder" },
            { GamepadButton::A, "A" },
            { GamepadButton::B, "B" },
            { GamepadButton::X, "X" },
            { GamepadButton::Y, "Y" },
        });
        static_assert(IsStrictlyIncreasing(kGamepadButtonNames), "The gamepad button name table must be sorted by value without duplicates.");

        constexpr auto kAllKeys = ExtractValues(kKeyNames);
        constexpr auto kAllMouseButtons = ExtractValues(kMouseButtonNames);
        constexpr auto kAllGamepadButtons = ExtractValues(kGamepadButtonNames);
    } // namespace

    std::string_view ToString(Key key) { return FindName(kKeyNames, key); }

    std::optional<Key> TryParseKey(std::string_view name) { return FindValue(kKeyNames, name); }

    std::string_view ToString(MouseButton button) { return FindName(kMouseButtonNames, button); }

    std::optional<MouseButton> TryParseMouseButton(std::string_view name) { return FindValue(kMouseButtonNames, name); }

    std::string_view ToString(GamepadButton button) { return FindName(kGamepadButtonNames, button); }

    std::optional<GamepadButton> TryParseGamepadButton(std::string_view name) { return FindValue(kGamepadButtonNames, name); }

    std::span<const Key> GetAllKeys() { return kAllKeys; }

    std::span<const MouseButton> GetAllMouseButtons() { return kAllMouseButtons; }

    std::span<const GamepadButton> GetAllGamepadButtons() { return kAllGamepadButtons; }
} // namespace Engine
