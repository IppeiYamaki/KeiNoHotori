#pragma once

#include <optional>
#include <span>
#include <string_view>

#include "Engine/Platform/Input.h"

namespace Engine {
    // キー・マウスのボタン・パッドのボタンの名前の表（enum の名前と同じ英語。"Space"、"F1"、"Semicolon"、"Left"、"DPadUp"）。
    // 「デバッグ」の窓の割り当ての文字と、操作の割り当ての保存（JSON。8a-2）と、「次に押された物を割り当てる」の走査（全部のキー）に使う。
    // 表は InputNames.cpp の配列 1 つで、Key を足したらそこにも足す（値の順。重なりと順は static_assert で、往復は Tests12 の組 input-names で確かめる）。
    // 名前は大文字と小文字を区別する（"space" は Space にならない）。

    /// @brief キーの名前。
    /// @param key キー
    /// @return 名前（表に無い値（Key に無い仮想キーコードを cast した物）なら空）
    [[nodiscard]] std::string_view ToString(Key key);

    /// @brief 名前からキー。
    /// @param name 名前（ToString が返す物と同じ文字）
    /// @return キー（無ければ std::nullopt）
    [[nodiscard]] std::optional<Key> TryParseKey(std::string_view name);

    /// @brief マウスのボタンの名前（"Left"、"Right"、"Middle"。表に無い値なら空）。
    [[nodiscard]] std::string_view ToString(MouseButton button);

    /// @brief 名前からマウスのボタン（無ければ std::nullopt）。
    [[nodiscard]] std::optional<MouseButton> TryParseMouseButton(std::string_view name);

    /// @brief パッドのボタンの名前（"A"、"DPadUp"、"LeftShoulder" など。表に無い値（ビットの和など）なら空）。
    [[nodiscard]] std::string_view ToString(GamepadButton button);

    /// @brief 名前からパッドのボタン（無ければ std::nullopt）。
    [[nodiscard]] std::optional<GamepadButton> TryParseGamepadButton(std::string_view name);

    /// @brief 表の全部のキー（値の順）。
    [[nodiscard]] std::span<const Key> GetAllKeys();

    /// @brief 表の全部のマウスのボタン（Left、Right、Middle の順）。
    [[nodiscard]] std::span<const MouseButton> GetAllMouseButtons();

    /// @brief 表の全部のパッドのボタン（ビットの順）。
    [[nodiscard]] std::span<const GamepadButton> GetAllGamepadButtons();
} // namespace Engine
