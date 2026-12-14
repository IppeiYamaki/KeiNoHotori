#include "Game/Ui/BindingNames.h"

#include <optional>
#include <string_view>
#include <vector>

#include "Engine/Platform/Input.h"
#include "Engine/Platform/InputNames.h"
#include "Game/GameActions.h"

namespace {
    /// @brief 案内に出す割り当てか（名前のあるキーか、マウスのボタン）。
    [[nodiscard]] bool IsShown(const Engine::InputBinding& binding) {
        return binding.m_source == Engine::InputSource::MouseButton || (binding.m_source == Engine::InputSource::Key && binding.m_code != 0);
    }

    /// @brief 操作の主の割り当て（無ければ std::nullopt）。
    [[nodiscard]] std::optional<Engine::InputBinding> FindPrimary(const Engine::InputActions& actions, std::string_view action, Engine::InputAxisPart part) {
        const std::optional<Engine::InputActionId> id = actions.FindAction(action);
        for (std::size_t index = 0; id.has_value() && index < actions.GetBindingCount(*id); ++index) {
            const Engine::InputBinding binding = actions.GetBinding(*id, index);
            if (IsShown(binding) && binding.m_part == part) {
                return binding;
            }
        }
        return std::nullopt;
    }
} // namespace

namespace BindingNames {
    std::wstring ToText(const Engine::InputBinding& binding) {
        if (binding.m_source == Engine::InputSource::MouseButton) {
            switch (static_cast<Engine::MouseButton>(binding.m_code)) {
            case Engine::MouseButton::Left:
                return L"左ボタン";
            case Engine::MouseButton::Right:
                return L"右ボタン";
            case Engine::MouseButton::Middle:
                return L"中ボタン";
            default:
                return L"マウス";
            }
        }
        if (binding.m_source != Engine::InputSource::Key || binding.m_code == 0) {
            return L"—";
        }
        const std::string_view name = Engine::ToString(static_cast<Engine::Key>(binding.m_code));
        if (name.size() == 6 && name.starts_with("Digit")) {
            return std::wstring(1, static_cast<wchar_t>(name[5]));
        }
        if (name == "Escape") {
            return L"Esc";
        }
        if (name == "Left") {
            return L"左の矢印";
        }
        if (name == "Right") {
            return L"右の矢印";
        }
        if (name == "Up") {
            return L"上の矢印";
        }
        if (name == "Down") {
            return L"下の矢印";
        }
        if (name.empty()) {
            return L"—";
        }
        return std::wstring(name.begin(), name.end());
    }

    std::wstring Primary(const Engine::InputActions& actions, std::string_view action, Engine::InputAxisPart part) {
        const std::optional<Engine::InputBinding> binding = FindPrimary(actions, action, part);
        return binding.has_value() ? ToText(*binding) : std::wstring(L"—");
    }

    std::wstring Click(const Engine::InputActions& actions, std::string_view action) {
        const std::optional<Engine::InputBinding> binding = FindPrimary(actions, action, Engine::InputAxisPart::Whole);
        if (!binding.has_value()) {
            return L"—";
        }
        if (binding->m_source == Engine::InputSource::MouseButton) {
            switch (static_cast<Engine::MouseButton>(binding->m_code)) {
            case Engine::MouseButton::Left:
                return L"左クリック";
            case Engine::MouseButton::Right:
                return L"右クリック";
            case Engine::MouseButton::Middle:
                return L"中クリック";
            default:
                return L"クリック";
            }
        }
        return ToText(*binding);
    }

    std::wstring Join(const Engine::InputActions& actions, std::string_view action, std::initializer_list<Engine::InputAxisPart> parts) {
        std::vector<std::wstring> texts;
        bool isAllSingle = true;
        for (const Engine::InputAxisPart part : parts) {
            texts.push_back(Primary(actions, action, part));
            isAllSingle = isAllSingle && texts.back().size() == 1 && texts.back() != L"—"; // 無い向きがあれば「・」でつなぐ
        }
        std::wstring result;
        for (std::size_t index = 0; index < texts.size(); ++index) {
            if (index > 0 && !isAllSingle) {
                result += L"・";
            }
            result += texts[index];
        }
        return result;
    }

    std::wstring Move(const Engine::InputActions& actions) {
        using Part = Engine::InputAxisPart;
        return Join(actions, GameActions::kMove, { Part::PositiveY, Part::NegativeX, Part::NegativeY, Part::PositiveX });
    }

    std::wstring RefusalText(Engine::InputBindingRefusal refusal) {
        switch (refusal) {
        case Engine::InputBindingRefusal::None:
            return L"";
        case Engine::InputBindingRefusal::NotRebindable:
            return L"それは割り当てられない（キーかマウスのボタンを押す）";
        case Engine::InputBindingRefusal::Gamepad:
            return L"パッドのボタンは、ここでは割り当てられない";
        case Engine::InputBindingRefusal::Alt:
            return L"Alt はマウスの固定を外すキーなので、割り当てられない";
        case Engine::InputBindingRefusal::MouseButton:
            return L"この操作には、マウスのボタンを割り当てられない（キーを押す）";
        case Engine::InputBindingRefusal::EscapeReserved:
            return L"Esc は、画面を戻るのとオプションを開くのに使うので、割り当てられない";
        case Engine::InputBindingRefusal::UsedByAction:
            return L"オプションのキーは、ほかの操作が使っているキーにできない";
        case Engine::InputBindingRefusal::UsedByOptions:
            return L"そのキーはオプションを開くのに使っているので、割り当てられない";
        case Engine::InputBindingRefusal::LastBinding:
            return L"行の最後の 1 本なので、消さない（ほかのキーに替えるのはよい）";
        }
        return L"割り当てられない";
    }
} // namespace BindingNames
