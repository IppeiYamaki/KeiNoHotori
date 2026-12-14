#include "Engine/Platform/InputBindingStore.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <utility>

#include "Engine/Platform/Input.h"
#include "Engine/Platform/InputBindingRules.h"
#include "Engine/Platform/InputNames.h"
#include "Engine/Platform/SaveStore.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 元の名前（InputSource の順。ファイルの形なので、変えない）。
        constexpr std::array<std::string_view, 9> kSourceNames = { "key", "mouseButton", "mouseMove", "mouseWheel", "gamepadButton", "gamepadLeftStick", "gamepadRightStick", "gamepadLeftTrigger", "gamepadRightTrigger" };
        static_assert(static_cast<std::size_t>(InputSource::GamepadRightTrigger) + 1 == kSourceNames.size());

        /// @brief 部分の名前（InputAxisPart の順。ファイルの形なので、変えない）。
        constexpr std::array<std::string_view, 7> kPartNames = { "whole", "x", "y", "positiveX", "negativeX", "positiveY", "negativeY" };
        static_assert(static_cast<std::size_t>(InputAxisPart::NegativeY) + 1 == kPartNames.size());

        /// @brief 名前の表の番号（無ければ空）。
        template <std::size_t N>
        [[nodiscard]] std::optional<std::size_t> FindNameIndex(const std::array<std::string_view, N>& names, std::string_view name) {
            for (std::size_t k = 0; k < N; ++k) {
                if (names[k] == name) {
                    return k;
                }
            }
            return std::nullopt;
        }

        /// @brief 遊ぶ人が替える割り当てか（キーかマウスのボタン。書くのと、保存から当てるのは、これだけ）。
        [[nodiscard]] bool IsEditable(const InputBinding& binding) { return binding.m_source == InputSource::Key || binding.m_source == InputSource::MouseButton; }

        /// @brief キーかマウスのボタンの名前（ほかの元と、名前の無い値（聞くための空の割り当て）では空）。
        [[nodiscard]] std::string_view GetCodeName(const InputBinding& binding) {
            switch (binding.m_source) {
            case InputSource::Key:
                return ToString(static_cast<Key>(binding.m_code));
            case InputSource::MouseButton:
                return ToString(static_cast<MouseButton>(binding.m_code));
            default:
                return {};
            }
        }

        /// @brief 操作の割り当てを、並びのまま集める。
        [[nodiscard]] std::vector<InputBinding> GetBindings(const InputActions& actions, InputActionId action) {
            std::vector<InputBinding> bindings;
            bindings.reserve(actions.GetBindingCount(action));
            for (std::size_t k = 0; k < actions.GetBindingCount(action); ++k) {
                bindings.push_back(actions.GetBinding(action, k));
            }
            return bindings;
        }

        /// @brief 操作の割り当てを、この並びにする。
        void SetBindings(InputActions& actions, InputActionId action, const std::vector<InputBinding>& bindings) {
            actions.ClearBindings(action);
            for (const InputBinding& binding : bindings) {
                actions.AddBinding(action, binding);
            }
        }

        /// @brief 1 本の割り当てを読む（読めなければ空）。
        [[nodiscard]] std::optional<InputBinding> ReadBinding(const JsonValue& value) {
            if (!value.IsObject()) {
                return std::nullopt;
            }
            const std::optional<std::size_t> source = FindNameIndex(kSourceNames, value.GetMemberString("source"));
            const std::optional<std::size_t> part = FindNameIndex(kPartNames, value.GetMemberString("part", "whole"));
            const double scale = value.GetMemberNumber("scale", 1.0);
            const int pad = value.GetMemberInt("pad", InputBinding::kAnyGamepad);
            if (!source || !part || !std::isfinite(scale) || pad < 0 || pad > 255) {
                return std::nullopt;
            }
            InputBinding binding;
            binding.m_source = static_cast<InputSource>(*source);
            binding.m_part = static_cast<InputAxisPart>(*part);
            binding.m_scale = static_cast<float>(scale);
            binding.m_gamepadIndex = static_cast<std::uint8_t>(pad);
            const std::string_view code = value.GetMemberString("code");
            switch (binding.m_source) {
            case InputSource::Key: {
                const std::optional<Key> key = TryParseKey(code);
                if (!key) {
                    return std::nullopt;
                }
                binding.m_code = static_cast<std::uint16_t>(*key);
                break;
            }
            case InputSource::MouseButton: {
                const std::optional<MouseButton> button = TryParseMouseButton(code);
                if (!button) {
                    return std::nullopt;
                }
                binding.m_code = static_cast<std::uint16_t>(*button);
                break;
            }
            case InputSource::GamepadButton: {
                const std::optional<GamepadButton> button = TryParseGamepadButton(code);
                if (!button) {
                    return std::nullopt;
                }
                binding.m_code = static_cast<std::uint16_t>(*button);
                break;
            }
            default:
                break; // ほかの元は、コードを使わない
            }
            return binding;
        }

        /// @brief 割り当ての配列を読む（配列でないか、読めない物が 1 本でもあれば空）。
        [[nodiscard]] std::optional<std::vector<InputBinding>> ReadBindings(const JsonValue* value) {
            const JsonArray* list = value != nullptr ? value->FindArray() : nullptr;
            if (list == nullptr) {
                return std::nullopt;
            }
            std::vector<InputBinding> bindings;
            for (const JsonValue& item : *list) {
                const std::optional<InputBinding> binding = ReadBinding(item);
                if (!binding) {
                    return std::nullopt;
                }
                bindings.push_back(*binding);
            }
            return bindings;
        }

        /// @brief 操作の、名前のあるキーとマウスのボタンを JSON の配列にする（無ければ空の配列）。
        [[nodiscard]] JsonValue WriteBindings(const InputActions& actions, InputActionId action) {
            JsonValue list = JsonValue::MakeArray();
            for (const InputBinding& binding : GetBindings(actions, action)) {
                const std::string_view code = GetCodeName(binding);
                if (code.empty()) {
                    continue;
                }
                JsonValue item = JsonValue::MakeObject();
                item.Set("source", kSourceNames[static_cast<std::size_t>(binding.m_source)]);
                item.Set("code", code);
                item.Set("part", kPartNames[static_cast<std::size_t>(binding.m_part)]);
                item.Set("scale", binding.m_scale);
                item.Set("pad", static_cast<int>(binding.m_gamepadIndex));
                list.Add(std::move(item));
            }
            return list;
        }
    } // namespace

    InputBindingStore::InputBindingStore(InputActions& actions, SaveStore& saveStore, const InputBindingRules& rules)
        : m_actions(&actions), m_saveStore(&saveStore), m_rules(&rules) {}

    void InputBindingStore::CaptureDefaults() {
        m_defaults.clear();
        for (std::size_t k = 0; k < m_actions->GetActionCount(); ++k) {
            const InputActionId action{ static_cast<std::uint32_t>(k) };
            const std::string_view name = m_actions->GetActionName(action);
            if (m_rules->IsRebindable(name)) {
                m_defaults.push_back(DefaultBindings{ .m_action = std::string(name), .m_bindings = GetBindings(*m_actions, action) });
            }
        }
        m_hasDefaults = true;
        if (!m_rules->AreDefaultsValid(*m_actions)) {
            ENGINE_LOG_ERROR("failed: the default input bindings break the rules, so the options action is not protected.");
            ENGINE_ASSERT(false, "The default input bindings break the rules of the options action, the back action or Escape.");
        }
    }

    InputBindingLoadResult InputBindingStore::Load() {
        if (!m_hasDefaults) {
            ENGINE_LOG_ERROR("failed: InputBindingStore::Load is called before CaptureDefaults. Nothing is changed.");
            ENGINE_ASSERT(false, "InputBindingStore::CaptureDefaults must be called before Load.");
            return InputBindingLoadResult::UsedDefaults;
        }
        // 前の Load の値と記録を混ぜない（読めない操作は、前に読んだ値でなく既定になる）
        m_unknownRecords.clear();
        ResetToDefaults();
        m_isLoaded = true;
        if (!m_saveStore->HasFile(kFileName)) {
            return InputBindingLoadResult::NoFile;
        }
        const std::optional<SaveDocument> document = m_saveStore->TryLoad(kFileName, kFormat);
        if (!document) {
            return InputBindingLoadResult::UsedDefaults; // 理由は SaveStore が出してあり、次の保存で本体を .broken に退かす
        }
        if (document->m_version != kVersion) {
            ENGINE_LOG_WARN(std::format("The input bindings have the version {} but {} is expected. The defaults are used.", document->m_version, kVersion));
            m_saveStore->MarkUnreadable(kFileName);
            return InputBindingLoadResult::UsedDefaults;
        }
        const JsonValue* records = document->m_data.Find("actions");
        if (records == nullptr || !records->IsArray()) {
            ENGINE_LOG_WARN("The input bindings have no actions array. The defaults are used.");
            m_saveStore->MarkUnreadable(kFileName);
            return InputBindingLoadResult::UsedDefaults;
        }
        const bool hasDiscarded = ApplyRecords(*records->FindArray());
        const bool isRepaired = Repair();
        if (!hasDiscarded && !isRepaired) {
            return InputBindingLoadResult::Loaded; // 登録の無い操作の書き戻しと、使わないパッドなどだけなら、ここに来る
        }
        m_saveStore->MarkUnreadable(kFileName);
        return InputBindingLoadResult::Repaired;
    }

    bool InputBindingStore::TrySave() {
        if (!m_isLoaded) {
            // 初期化の途中で失敗した後の、終わるときの保存でも呼ばれるので、アサートしない（元の失敗を見やすくする）
            ENGINE_LOG_ERROR("failed: InputBindingStore::TrySave is called before Load. The file is not changed.");
            return false;
        }
        Repair();
        std::vector<std::string_view> writtenNames;
        JsonValue records = JsonValue::MakeArray();
        for (std::size_t k = 0; k < m_actions->GetActionCount(); ++k) {
            const InputActionId action{ static_cast<std::uint32_t>(k) };
            const std::string_view name = m_actions->GetActionName(action);
            if (!m_rules->IsRebindable(name)) {
                continue;
            }
            JsonValue bindings = WriteBindings(*m_actions, action);
            if (bindings.GetSize() == 0) {
                continue;
            }
            JsonValue record = JsonValue::MakeObject();
            record.Set("name", name);
            record.Set("bindings", std::move(bindings));
            records.Add(std::move(record));
            writtenNames.push_back(name);
        }
        // 登録の無い操作の記録を、元の順で書き戻す（読んだ後に登録され、上で書いた操作の分は書かない）
        const auto isWritten = [&writtenNames](const JsonValue& record) { return std::ranges::find(writtenNames, record.GetMemberString("name")) != writtenNames.end(); };
        bool hasReplaced = false;
        for (const JsonValue& record : m_unknownRecords) {
            if (isWritten(record)) {
                hasReplaced = true;
            }
            else {
                records.Add(record);
            }
        }
        if (hasReplaced) {
            m_saveStore->MarkUnreadable(kFileName); // 書かない記録の値は本体から無くなるので、本体を .broken に残す
        }
        JsonValue data = JsonValue::MakeObject();
        data.Set("actions", std::move(records));
        if (!m_saveStore->TrySave(kFileName, kFormat, kVersion, std::move(data))) {
            return false;
        }
        std::erase_if(m_unknownRecords, isWritten);
        return true;
    }

    void InputBindingStore::ResetToDefaults() {
        if (!m_hasDefaults) {
            ENGINE_LOG_ERROR("failed: InputBindingStore::ResetToDefaults is called before CaptureDefaults. Nothing is changed.");
            ENGINE_ASSERT(false, "InputBindingStore::CaptureDefaults must be called before ResetToDefaults.");
            return;
        }
        for (const DefaultBindings& defaults : m_defaults) {
            if (const std::optional<InputActionId> action = m_actions->FindAction(defaults.m_action)) {
                SetBindings(*m_actions, *action, defaults.m_bindings);
            }
        }
    }

    bool InputBindingStore::RestoreDefault(InputActionId action) {
        const std::string_view name = m_actions->GetActionName(action);
        const auto found = std::ranges::find(m_defaults, name, &DefaultBindings::m_action);
        if (found == m_defaults.end() || GetBindings(*m_actions, action) == found->m_bindings) {
            return false;
        }
        SetBindings(*m_actions, action, found->m_bindings);
        return true;
    }

    bool InputBindingStore::Repair() {
        bool isChanged = false;
        // 先に Esc をほかの操作から外す。戻した既定がオプションを開く操作と重なることがあるので、オプションを開く操作は後に調べる
        for (std::size_t k = 0; k < m_actions->GetActionCount(); ++k) {
            const InputActionId action{ static_cast<std::uint32_t>(k) };
            if (!m_rules->UsesReservedEscape(*m_actions, action)) {
                continue;
            }
            ENGINE_LOG_WARN(std::format("The input action {} uses Escape, which is reserved. Its defaults are used.", m_actions->GetActionName(action)));
            isChanged = RestoreDefault(action) || isChanged;
        }
        if (m_rules->IsOptionsValid(*m_actions)) {
            return isChanged;
        }
        ENGINE_LOG_WARN(std::format("The bindings of the options action {} cannot be used. Its defaults are used.", m_rules->GetOptionsAction()));
        if (const std::optional<InputActionId> options = m_actions->FindAction(m_rules->GetOptionsAction())) {
            isChanged = RestoreDefault(*options) || isChanged;
        }
        if (!m_rules->IsOptionsValid(*m_actions)) {
            // 登録した既定が決まりに合わない（CaptureDefaults がアサートで知らせる）。戻す先が無いので、繰り返さない
            ENGINE_LOG_ERROR("failed: the options action cannot be repaired with its defaults, so it is not protected.");
        }
        return isChanged;
    }

    bool InputBindingStore::ApplyRecords(const JsonArray& records) {
        bool hasDiscarded = false;
        std::vector<std::string_view> appliedNames;
        for (std::size_t k = 0; k < records.size(); ++k) {
            const JsonValue& record = records[k];
            const std::string_view name = record.GetMemberString("name");
            if (name.empty()) {
                ENGINE_LOG_WARN(std::format("The input bindings record {} has no action name and is skipped.", k));
                hasDiscarded = true;
                continue;
            }
            const std::optional<InputActionId> action = m_actions->FindAction(name);
            if (!action) {
                m_unknownRecords.push_back(record); // 中が読めなくても、そのまま持つ（使わない）
                continue;
            }
            if (!m_rules->IsRebindable(name)) {
                ENGINE_LOG_WARN(std::format("The input action {} is fixed and its saved bindings are skipped.", name));
                hasDiscarded = true;
                continue;
            }
            const std::optional<std::vector<InputBinding>> bindings = ReadBindings(record.Find("bindings"));
            if (!bindings) {
                ENGINE_LOG_WARN(std::format("The saved bindings of the input action {} cannot be read and are skipped.", name));
                hasDiscarded = true;
                continue;
            }
            // キーとマウスのボタンだけを置き換え、ほか（パッドなど）は今の物（既定）を、その後ろに並べる
            std::vector<InputBinding> merged;
            for (const InputBinding& binding : *bindings) {
                if (!IsEditable(binding)) {
                    continue;
                }
                if (!m_rules->IsSavedBindingAllowed(name, binding)) {
                    ENGINE_LOG_WARN(std::format("The input action {} does not take a mouse button, and the saved one is skipped.", name));
                    hasDiscarded = true;
                    continue;
                }
                merged.push_back(binding);
            }
            if (merged.empty()) {
                continue; // 使える物が無ければ、今の物のまま
            }
            if (std::ranges::find(appliedNames, name) != appliedNames.end()) {
                ENGINE_LOG_WARN(std::format("The input action {} is saved more than once. The last usable one is used.", name));
                hasDiscarded = true;
            }
            for (const InputBinding& binding : GetBindings(*m_actions, *action)) {
                if (!IsEditable(binding)) {
                    merged.push_back(binding);
                }
            }
            SetBindings(*m_actions, *action, merged);
            appliedNames.push_back(name);
        }
        return hasDiscarded;
    }
} // namespace Engine
