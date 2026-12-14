#pragma once

#include <initializer_list>
#include <string>
#include <string_view>

#include "Engine/Platform/InputActions.h"
#include "Engine/Platform/InputBindingRules.h"

/// @brief 操作の割り当てを画面の字にする（G01a ④。Game00 の BindingNames を写して Game01 の物にした）。キーの割り当ての画面と、案内の字（⑤）が使う。
/// @note  パッドの割り当ては出さない（「—」）。案内に出すのは、その操作の主の割り当て（キーかマウスのボタンの 1 本目）。無ければ「—」。
namespace BindingNames {
    /// @brief 1 本の割り当ての字（数字のキーは数字だけ、矢印のキーは「上の矢印」など、マウスのボタンは「左ボタン」など。聞くための空の割り当てとパッドは「—」）。
    [[nodiscard]] std::wstring ToText(const Engine::InputBinding& binding);

    /// @brief 操作の主の割り当ての字（「E」「左ボタン」「Space」）。
    /// @param actions 割り当て
    /// @param action  操作の名前（GameActions.h）
    /// @param part    向き（歩くの上下左右のほかは Whole）
    [[nodiscard]] std::wstring Primary(const Engine::InputActions& actions, std::string_view action, Engine::InputAxisPart part = Engine::InputAxisPart::Whole);

    /// @brief 操作の主の割り当てを、押す所の字にする（マウスのボタンは「左クリック」「右クリック」「中クリック」、キーはキーの字）。
    [[nodiscard]] std::wstring Click(const Engine::InputActions& actions, std::string_view action);

    /// @brief 1 つの操作の、いくつかの向きの主の割り当てを並べた字（全部 1 字なら続けて「WASD」、そうでなければ「上の矢印・A・S・D」）。
    [[nodiscard]] std::wstring Join(const Engine::InputActions& actions, std::string_view action, std::initializer_list<Engine::InputAxisPart> parts);

    /// @brief 歩く 4 つ（前・左・後ろ・右の順。既定は「WASD」）。
    [[nodiscard]] std::wstring Move(const Engine::InputActions& actions);

    /// @brief 割り当てを断った・消さなかった理由の、遊ぶ人に見せる字（None は空）。
    [[nodiscard]] std::wstring RefusalText(Engine::InputBindingRefusal refusal);
} // namespace BindingNames
