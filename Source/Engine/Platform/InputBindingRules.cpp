#include "Engine/Platform/InputBindingRules.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>

#include "Engine/Platform/Input.h"
#include "Engine/Platform/InputNames.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        [[nodiscard]] bool Contains(const std::vector<std::string>& names, std::string_view name) {
            return std::ranges::find(names, name) != names.end();
        }

        [[nodiscard]] bool IsKey(const InputBinding& binding, Key key) {
            return binding.m_source == InputSource::Key && binding.m_code == static_cast<std::uint16_t>(key);
        }

        /// @brief 名前のあるキーか、マウスのボタンか（聞くための空の割り当て（キーの 0）は、名前が無いので false）。
        [[nodiscard]] bool IsNamedKeyOrMouseButton(const InputBinding& binding) {
            switch (binding.m_source) {
            case InputSource::Key:
                return !ToString(static_cast<Key>(binding.m_code)).empty();
            case InputSource::MouseButton:
                return !ToString(static_cast<MouseButton>(binding.m_code)).empty();
            default:
                return false;
            }
        }

        /// @brief 同じキーか、同じマウスのボタンか（部分と倍率は見ない）。
        [[nodiscard]] bool IsSameInput(const InputBinding& a, const InputBinding& b) { return a.m_source == b.m_source && a.m_code == b.m_code; }

        /// @brief 操作が、binding と同じ物を使っているか。
        [[nodiscard]] bool UsesInput(const InputActions& actions, InputActionId action, const InputBinding& binding) {
            for (std::size_t k = 0; k < actions.GetBindingCount(action); ++k) {
                if (IsSameInput(actions.GetBinding(action, k), binding)) {
                    return true;
                }
            }
            return false;
        }
    } // namespace

    InputBindingRules::InputBindingRules(InputBindingRulesDesc desc) : m_desc(std::move(desc)) {}

    bool InputBindingRules::IsRebindable(std::string_view action) const {
        const bool isBack = !m_desc.m_backAction.empty() && action == m_desc.m_backAction;
        return !isBack && !Contains(m_desc.m_fixedActions, action);
    }

    bool InputBindingRules::IsSavedBindingAllowed(std::string_view action, const InputBinding& binding) const {
        return binding.m_source != InputSource::MouseButton || !Contains(m_desc.m_keyboardOnlyActions, action);
    }

    InputBindingRefusal InputBindingRules::CheckNew(const InputActions& actions, InputActionId action, const InputBinding& binding) const {
        if (action.m_index >= actions.GetActionCount() || !IsRebindable(actions.GetActionName(action))) {
            return InputBindingRefusal::NotRebindable;
        }
        if (binding.m_source == InputSource::GamepadButton) {
            return InputBindingRefusal::Gamepad;
        }
        if (!IsNamedKeyOrMouseButton(binding)) {
            return InputBindingRefusal::NotRebindable; // 押す物でない割り当てと、聞くための空の割り当て（ListenForNextBinding からは来ない）
        }
        if (IsKey(binding, Key::Alt)) {
            return InputBindingRefusal::Alt;
        }
        const std::string_view name = actions.GetActionName(action);
        const bool isOptions = !m_desc.m_optionsAction.empty() && name == m_desc.m_optionsAction;
        if (binding.m_source == InputSource::MouseButton && (isOptions || Contains(m_desc.m_keyboardOnlyActions, name))) {
            return InputBindingRefusal::MouseButton;
        }
        if (isOptions) {
            return IsUsedByAnotherAction(actions, action, binding) ? InputBindingRefusal::UsedByAction : InputBindingRefusal::None;
        }
        if (!m_desc.m_backAction.empty() && IsKey(binding, Key::Escape)) {
            return InputBindingRefusal::EscapeReserved;
        }
        if (!m_desc.m_optionsAction.empty()) {
            const std::optional<InputActionId> options = actions.FindAction(m_desc.m_optionsAction);
            if (options && UsesInput(actions, *options, binding)) {
                return InputBindingRefusal::UsedByOptions;
            }
        }
        return InputBindingRefusal::None;
    }

    bool InputBindingRules::HasOverlap(const InputActions& actions, InputActionId action, std::size_t bindingIndex) const {
        if (action.m_index >= actions.GetActionCount() || bindingIndex >= actions.GetBindingCount(action)) {
            return false;
        }
        const std::string_view name = actions.GetActionName(action);
        const InputBinding binding = actions.GetBinding(action, bindingIndex);
        if (!HasRow(name) || !IsNamedKeyOrMouseButton(binding)) {
            return false;
        }
        for (std::size_t k = 0; k < actions.GetActionCount(); ++k) {
            const InputActionId other{ static_cast<std::uint32_t>(k) };
            const std::string_view otherName = actions.GetActionName(other);
            const bool isAllowed = std::ranges::any_of(m_desc.m_allowedOverlaps, [name, otherName](const std::pair<std::string, std::string>& pair) {
                return (pair.first == name && pair.second == otherName) || (pair.first == otherName && pair.second == name);
            });
            if (isAllowed || !HasRow(otherName)) {
                continue;
            }
            for (std::size_t b = 0; b < actions.GetBindingCount(other); ++b) {
                const InputBinding otherBinding = actions.GetBinding(other, b);
                const bool isSameRow = other == action && otherBinding.m_part == binding.m_part; // 自分と、同じ行の主と副
                if (!isSameRow && IsSameInput(otherBinding, binding)) {
                    return true;
                }
            }
        }
        return false;
    }

    bool InputBindingRules::UsesReservedEscape(const InputActions& actions, InputActionId action) const {
        if (m_desc.m_backAction.empty() || action.m_index >= actions.GetActionCount()) {
            return false;
        }
        const std::string_view name = actions.GetActionName(action);
        if (!IsRebindable(name) || name == m_desc.m_optionsAction) {
            return false;
        }
        return UsesInput(actions, action, InputBinding::FromKey(Key::Escape));
    }

    bool InputBindingRules::IsOptionsValid(const InputActions& actions) const {
        if (m_desc.m_optionsAction.empty()) {
            return true;
        }
        const std::optional<InputActionId> options = actions.FindAction(m_desc.m_optionsAction);
        if (!options) {
            return false;
        }
        bool hasKey = false;
        for (std::size_t k = 0; k < actions.GetBindingCount(*options); ++k) {
            const InputBinding binding = actions.GetBinding(*options, k);
            if (binding.m_source == InputSource::MouseButton) {
                return false;
            }
            if (binding.m_source != InputSource::Key || binding.m_code == 0) {
                continue; // パッドなどは、キーで使えるかに関わらない。キーの 0 は、聞くための空の割り当て
            }
            if (!IsNamedKeyOrMouseButton(binding) || IsKey(binding, Key::Alt) || IsUsedByAnotherAction(actions, *options, binding)) {
                return false;
            }
            hasKey = true;
        }
        return hasKey;
    }

    bool InputBindingRules::AreDefaultsValid(const InputActions& actions) const {
        const std::string& optionsName = m_desc.m_optionsAction;
        const std::string& backName = m_desc.m_backAction;
        if (optionsName.empty() && backName.empty()) {
            return true;
        }
        if (optionsName.empty() || backName.empty()) {
            ENGINE_LOG_ERROR("failed: only one of the options action and the back action is given. Give both or neither.");
            return false;
        }
        if (optionsName == backName) {
            ENGINE_LOG_ERROR(std::format("failed: the options action and the back action have the same name {}.", optionsName));
            return false;
        }
        // ここから先は、合わない物を全部出す
        std::vector<std::string> problems;
        if (Contains(m_desc.m_fixedActions, optionsName)) {
            problems.push_back(std::format("failed: the options action {} is a fixed action.", optionsName));
        }
        if (!Contains(m_desc.m_fixedActions, backName)) {
            problems.push_back(std::format("failed: the back action {} is not a fixed action.", backName));
        }
        const InputBinding escape = InputBinding::FromKey(Key::Escape);
        const std::optional<InputActionId> options = actions.FindAction(optionsName);
        if (!options) {
            problems.push_back(std::format("failed: the options action {} is not registered.", optionsName));
        }
        else {
            std::size_t escapeCount = 0;
            std::size_t otherCount = 0;
            for (std::size_t k = 0; k < actions.GetBindingCount(*options); ++k) {
                const InputBinding binding = actions.GetBinding(*options, k);
                if (IsKey(binding, Key::Escape)) {
                    ++escapeCount;
                }
                else if (binding.m_source == InputSource::MouseButton || (binding.m_source == InputSource::Key && binding.m_code != 0)) {
                    ++otherCount;
                }
            }
            if (escapeCount != 1 || otherCount != 0) {
                problems.push_back(std::format("failed: the default of the options action {} must be only one Escape key and no mouse button.", optionsName));
            }
        }
        const std::optional<InputActionId> back = actions.FindAction(backName);
        if (!back) {
            problems.push_back(std::format("failed: the back action {} is not registered.", backName));
        }
        else if (!UsesInput(actions, *back, escape)) {
            problems.push_back(std::format("failed: the back action {} does not use Escape.", backName));
        }
        for (std::size_t k = 0; k < actions.GetActionCount(); ++k) {
            const InputActionId action{ static_cast<std::uint32_t>(k) };
            const std::string_view name = actions.GetActionName(action);
            if (name != optionsName && name != backName && UsesInput(actions, action, escape)) {
                problems.push_back(std::format("failed: the input action {} uses Escape by default, which only the options action and the back action can use.", name));
            }
        }
        for (const std::string& problem : problems) {
            ENGINE_LOG_ERROR(problem);
        }
        return problems.empty();
    }

    bool InputBindingRules::HasRow(std::string_view action) const { return IsRebindable(action) && !Contains(m_desc.m_unlistedActions, action); }

    bool InputBindingRules::IsUsedByAnotherAction(const InputActions& actions, InputActionId action, const InputBinding& binding) const {
        for (std::size_t k = 0; k < actions.GetActionCount(); ++k) {
            const InputActionId other{ static_cast<std::uint32_t>(k) };
            if (other == action) {
                continue;
            }
            const bool isSharedEscape = IsKey(binding, Key::Escape) && !m_desc.m_backAction.empty() && actions.GetActionName(other) == m_desc.m_backAction;
            if (!isSharedEscape && UsesInput(actions, other, binding)) {
                return true;
            }
        }
        return false;
    }
} // namespace Engine
