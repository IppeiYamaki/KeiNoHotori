#include "Engine/DebugTools/InputDebugWindow.h"

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <string>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/Platform/Input.h"
#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/Vector2.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        /// @brief パッドのボタンと、窓に出す名前。
        struct GamepadButtonName {
            GamepadButton m_button;
            const char* m_name;
        };

        constexpr std::array<GamepadButtonName, 14> kGamepadButtonNames = { {
            { GamepadButton::A, "A" },
            { GamepadButton::B, "B" },
            { GamepadButton::X, "X" },
            { GamepadButton::Y, "Y" },
            { GamepadButton::LeftShoulder, "LB" },
            { GamepadButton::RightShoulder, "RB" },
            { GamepadButton::Back, "Back" },
            { GamepadButton::Start, "Start" },
            { GamepadButton::LeftStick, "LS" },
            { GamepadButton::RightStick, "RS" },
            { GamepadButton::DPadUp, "Up" },
            { GamepadButton::DPadDown, "Down" },
            { GamepadButton::DPadLeft, "Left" },
            { GamepadButton::DPadRight, "Right" },
        } };
    } // namespace

    InputDebugWindow::InputDebugWindow(DebugImGuiSystem& imGuiSystem, const Input& input) : m_imGuiSystem(&imGuiSystem), m_input(&input) {
        // 既定の配置では見る物のタブ（ログと同じ節）
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::Bottom);
    }

    void InputDebugWindow::SetEnabled(bool isEnabled) {
        m_isFocusRequested = isEnabled && !m_isEnabled;
        m_isEnabled = isEnabled;
    }

    void InputDebugWindow::Show() {
        if (!m_isEnabled) {
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        if (m_isFocusRequested) {
            ImGui::SetNextWindowFocus();
            m_isFocusRequested = false;
        }
        const std::string title = std::string(SelectDebugText(language, "入力の様子", "Input Debugger")) + "###" + kWindowId;
        if (ImGui::Begin(title.c_str(), &m_isEnabled)) {
            ImGui::SeparatorText(SelectDebugText(language, "パッド###Gamepad", "Gamepad"));
            const Input& input = *m_input;
            for (std::size_t index = 0; index < Input::kGamepadCount; ++index) {
                if (!input.IsGamepadConnected(index)) {
                    ImGui::TextDisabled("%zu: %s", index, SelectDebugText(language, "つながっていない", "not connected"));
                    continue;
                }
                std::string buttons;
                for (const GamepadButtonName& entry : kGamepadButtonNames) {
                    if (input.IsGamepadButtonDown(index, entry.m_button)) {
                        buttons += buttons.empty() ? "" : " ";
                        buttons += entry.m_name;
                    }
                }
                ImGui::Text("%zu: %s", index, buttons.empty() ? "-" : buttons.c_str());
                const Vector2 left = input.GetGamepadLeftStick(index);
                const Vector2 right = input.GetGamepadRightStick(index);
                ImGui::Text("   L (%.2f, %.2f)  R (%.2f, %.2f)  LT %.2f  RT %.2f", left.x, left.y, right.x, right.y, input.GetGamepadLeftTrigger(index),
                    input.GetGamepadRightTrigger(index));
            }
            ImGui::TextDisabled("%s", SelectDebugText(language, "操作の割り当ては「編集 > プロジェクトの設定」の「入力」", "Action bindings are in Edit > Project Settings > Input"));
        }
        ImGui::End();
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
