#include "Engine/Platform/InputRebinder.h"

#include <string_view>

#include "Engine/Platform/Input.h"
#include "Engine/Platform/InputNames.h"

namespace Engine {
    namespace {
        /// @brief 札にする割り当てか（キーかマウスのボタン。空の割り当ても入る）。
        [[nodiscard]] bool IsSlot(const InputBinding& binding) { return binding.m_source == InputSource::Key || binding.m_source == InputSource::MouseButton; }

        /// @brief 名前のある、キーかマウスのボタンか（空の割り当ては入らない）。
        [[nodiscard]] bool IsNamed(const InputBinding& binding) {
            switch (binding.m_source) {
            case InputSource::Key:
                return !ToString(static_cast<Key>(binding.m_code)).empty();
            case InputSource::MouseButton:
                return !ToString(static_cast<MouseButton>(binding.m_code)).empty();
            default:
                return false;
            }
        }
    } // namespace

    InputRebinder::InputRebinder(InputActions& actions, const InputBindingRules& rules) : m_actions(&actions), m_rules(&rules) {}

    InputRebinder::~InputRebinder() { Cancel(); }

    std::vector<std::size_t> InputRebinder::GetSlots(InputActionId action, InputAxisPart part) const {
        std::vector<std::size_t> slots;
        if (action.m_index >= m_actions->GetActionCount()) {
            return slots;
        }
        for (std::size_t k = 0; k < m_actions->GetBindingCount(action); ++k) {
            const InputBinding binding = m_actions->GetBinding(action, k);
            if (IsSlot(binding) && binding.m_part == part) {
                slots.push_back(k);
            }
        }
        return slots;
    }

    bool InputRebinder::TryBegin(InputActionId action, InputAxisPart part, std::size_t slot) {
        // 別の待ちも横取りしない（InputActions の待ちは 1 つだけ）
        if (m_listening || m_actions->IsListening() || !IsRebindable(action)) {
            return false;
        }
        const std::vector<std::size_t> slots = GetSlots(action, part);
        if (slot > slots.size()) {
            return false;
        }
        Listening listening;
        listening.m_action = action;
        listening.m_isAdded = slot == slots.size();
        if (listening.m_isAdded) {
            // 聞く先がまだ無いので、どのキーにも当たらない空の割り当て（キーの 0）を足す
            listening.m_original.m_part = part;
            listening.m_index = m_actions->AddBinding(action, listening.m_original);
        }
        else {
            listening.m_index = slots[slot];
            listening.m_original = m_actions->GetBinding(action, listening.m_index);
        }
        listening.m_count = m_actions->GetBindingCount(action);
        m_actions->ListenForNextBinding(action, listening.m_index, IsOptions(action) ? std::nullopt : std::optional<Key>(Key::Escape));
        m_listening = listening;
        return true;
    }

    std::optional<InputRebindResult> InputRebinder::Update() {
        // 受け取って札が変わった後に InputActions がまだ聞いていれば、それは別の待ちなので、終わるのを待たずに調べる
        if (!m_listening || (m_actions->IsListening() && !IsTaken(*m_listening))) {
            return std::nullopt;
        }
        return Finish(true);
    }

    void InputRebinder::Cancel() {
        if (!m_listening) {
            return;
        }
        // 受け取って札が変わった後の待ちは別の待ちなので、止めない（札が変わる前は、別の待ちと見分けられない）
        if (!IsTaken(*m_listening)) {
            m_actions->CancelListening();
        }
        Finish(false);
    }

    InputBindingRefusal InputRebinder::TryRemove(InputActionId action, InputAxisPart part, std::size_t slot) {
        // 聞いている間に番号がずれると、待ちが別の割り当てを替えるので、消さない
        if (m_listening || m_actions->IsListening() || !IsRebindable(action)) {
            return InputBindingRefusal::NotRebindable;
        }
        const std::vector<std::size_t> slots = GetSlots(action, part);
        if (slot >= slots.size()) {
            return InputBindingRefusal::NotRebindable;
        }
        if (IsUsable(action, m_actions->GetBinding(action, slots[slot]))) {
            std::size_t usableCount = 0;
            for (const std::size_t index : slots) {
                usableCount += IsUsable(action, m_actions->GetBinding(action, index)) ? 1 : 0;
            }
            if (usableCount < 2) {
                return InputBindingRefusal::LastBinding;
            }
        }
        Erase(action, slots[slot]);
        return InputBindingRefusal::None;
    }

    bool InputRebinder::IsRebindable(InputActionId action) const {
        return action.m_index < m_actions->GetActionCount() && m_rules->IsRebindable(m_actions->GetActionName(action));
    }

    bool InputRebinder::IsOptions(InputActionId action) const {
        const std::string_view options = m_rules->GetOptionsAction();
        return !options.empty() && m_actions->GetActionName(action) == options;
    }

    bool InputRebinder::IsUsable(InputActionId action, const InputBinding& binding) const {
        return IsOptions(action) ? m_rules->CheckNew(*m_actions, action, binding) == InputBindingRefusal::None : IsNamed(binding);
    }

    bool InputRebinder::IsInPlace(const Listening& listening) const {
        if (m_actions->GetBindingCount(listening.m_action) != listening.m_count) {
            return false;
        }
        const InputBinding binding = m_actions->GetBinding(listening.m_action, listening.m_index);
        return binding.m_part == listening.m_original.m_part && binding.m_scale == listening.m_original.m_scale;
    }

    bool InputRebinder::IsTaken(const Listening& listening) const {
        if (!IsInPlace(listening)) {
            return false;
        }
        const InputBinding binding = m_actions->GetBinding(listening.m_action, listening.m_index);
        return binding.m_source != listening.m_original.m_source || binding.m_code != listening.m_original.m_code;
    }

    InputRebindResult InputRebinder::Finish(bool canAccept) {
        const Listening listening = *m_listening;
        m_listening.reset();
        if (!IsInPlace(listening)) {
            return InputRebindResult{}; // ほかの人が割り当てを替えたので、札に触らない
        }
        InputBindingRefusal refusal = InputBindingRefusal::None;
        if (canAccept && IsTaken(listening)) {
            refusal = m_rules->CheckNew(*m_actions, listening.m_action, m_actions->GetBinding(listening.m_action, listening.m_index));
            if (refusal == InputBindingRefusal::None) {
                return InputRebindResult{ .m_kind = InputRebindResult::Kind::Accepted };
            }
        }
        // 前の割り当てに戻す（足した札なら、その札だけを消す）。場所が同じことは、上で見た
        if (listening.m_isAdded) {
            Erase(listening.m_action, listening.m_index);
        }
        else {
            m_actions->SetBinding(listening.m_action, listening.m_index, listening.m_original);
        }
        // オプションを開く操作は Esc も割り当てられるので、マウスのボタンでやめる
        const bool isMouseCancel = refusal == InputBindingRefusal::MouseButton && IsOptions(listening.m_action);
        if (refusal == InputBindingRefusal::None || isMouseCancel) {
            return InputRebindResult{};
        }
        return InputRebindResult{ .m_kind = InputRebindResult::Kind::Refused, .m_refusal = refusal };
    }

    void InputRebinder::Erase(InputActionId action, std::size_t index) {
        std::vector<InputBinding> bindings;
        for (std::size_t k = 0; k < m_actions->GetBindingCount(action); ++k) {
            if (k != index) {
                bindings.push_back(m_actions->GetBinding(action, k));
            }
        }
        // 番号で 1 本だけ消す口は無いので、並びを保って入れ直す
        m_actions->ClearBindings(action);
        for (const InputBinding& binding : bindings) {
            m_actions->AddBinding(action, binding);
        }
    }
} // namespace Engine
