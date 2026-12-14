#pragma once

#include <cstddef>
#include <span>
#include <string_view>

#include "Engine/Platform/InputActions.h"
#include "Engine/Platform/InputBindingRules.h"

/// @brief GameInput::RegisterActions が登録した物のうち、GameMain が持つ持ち手。
struct GameInputHandles final {
    Engine::InputActionMapId m_playMap;             ///< 組 Play（オプションを開いている間は止める）
    Engine::InputActionMapId m_flowMap;             ///< 組 Flow（同じ）
    Engine::InputActionId m_screenshotAction;       ///< 操作 Screenshot（F9、パッドの Start）
    Engine::InputActionId m_toggleFullscreenAction; ///< 操作 ToggleFullscreen（F11）
    Engine::InputActionId m_reloadShadersAction;    ///< 操作 ReloadShaders（F5。ENGINE_DEBUG_TOOLS の時だけ登録し、ほかは無効の持ち手）
};

/// @brief キーの割り当ての画面の 1 行（操作と向き）。
struct KeyBindingRow final {
    std::size_t m_page;           ///< 頁（0 から）
    std::string_view m_action;    ///< 操作の名前（GameActions.h）
    Engine::InputAxisPart m_part; ///< 向き（Move の上下左右のほかは Whole）
    const wchar_t* m_label;       ///< 画面に出す名前
};

/// @brief Game の操作の登録と、割り当てを替える時の決まり（G01a ④）。Engine の窓やゲームの画面に触れないので、TestsG01 からも呼ぶ。
/// @note  名前は GameActions.h の定数、割り当てはここにだけ書く（FW12-INP-001）。操作を足したら、MakeBindingRulesDesc と GetBindingRows も見直す。
namespace GameInput {
    /// @brief Game の操作を全部登録する（組 System・Play・Flow・Menu）。起動時に 1 回。
    [[nodiscard]] GameInputHandles RegisterActions(Engine::InputActions& actions);

    /// @brief 割り当てを替える時の決まり（替えない操作、行の無い操作、キーだけの操作、重なってよい組、オプションを開く操作と画面を戻る操作）。
    [[nodiscard]] Engine::InputBindingRulesDesc MakeBindingRulesDesc();

    /// @brief キーの割り当ての画面に並べる行（頁の順、頁の中は上から）。
    [[nodiscard]] std::span<const KeyBindingRow> GetBindingRows();

    /// @brief キーの割り当ての画面の頁の名前（GetBindingRows の m_page の番号の順）。
    [[nodiscard]] std::span<const wchar_t* const> GetBindingPageLabels();
} // namespace GameInput
