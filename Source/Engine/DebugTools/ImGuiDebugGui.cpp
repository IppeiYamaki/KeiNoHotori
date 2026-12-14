#include "Engine/DebugTools/ImGuiDebugGui.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cmath>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        /// @brief 色の欄のフラグ。色を選ぶ窓、右クリックの設定（ImGui 全体の設定を変えてしまう）、ドラッグでの色の受け渡しを出さない。
        ///        表示と入力を RGB の 0〜1 に固定する（固定しないと、ImGui 全体の設定（HSV など）を受け継ぐ）。
        constexpr ImGuiColorEditFlags kColorEditFlags = ImGuiColorEditFlags_NoPicker | ImGuiColorEditFlags_NoOptions | ImGuiColorEditFlags_NoDragDrop |
            ImGuiColorEditFlags_Float | ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_InputRGB;

        constexpr const char* kNumberFormat = "%.3f"; ///< 数の欄の書式（SceneDebugPanel の Transform と同じ）

        /// @brief ImGui に渡す範囲とフラグ。
        struct DragRange final {
            float m_min = 0.0f;
            float m_max = 0.0f;
            ImGuiSliderFlags m_flags = ImGuiSliderFlags_None;
        };

        /// @brief min < max のときだけ範囲に収める（ドラッグした値も打った値も）。それ以外は範囲なし（0, 0）にする。
        /// @note  ImGui は min == max（0 以外）も範囲として扱い、ドラッグで min に固まる。範囲なしで AlwaysClamp を付けると 0 に固まる。
        [[nodiscard]] DragRange MakeDragRange(float min, float max) {
            if (min < max) {
                return { min, max, ImGuiSliderFlags_AlwaysClamp };
            }
            return {};
        }

        /// @brief すべて有限の値か（範囲なしの欄に打った nan、inf、1e39 などを捨てるため）。
        [[nodiscard]] bool IsFinite(std::span<const float> values) {
            return std::all_of(values.begin(), values.end(), [](float value) { return std::isfinite(value); });
        }

        /// @brief 色の成分を 0〜1 に収める（ImGui の Float の色の欄は、打った値を収めない）。
        [[nodiscard]] float ClampColor(float component) { return std::clamp(component, 0.0f, 1.0f); }
    } // namespace

    bool ImGuiDebugGui::Edit(const char* label, float& value, float speed, float min, float max) {
        const DragRange range = MakeDragRange(min, max);
        float edited = value;
        if (!ImGui::DragFloat(label, &edited, speed, range.m_min, range.m_max, kNumberFormat, range.m_flags) || !std::isfinite(edited)) {
            return false;
        }
        value = edited;
        return true;
    }

    bool ImGuiDebugGui::Edit(const char* label, bool& isChecked) {
        bool isEditedChecked = isChecked;
        if (!ImGui::Checkbox(label, &isEditedChecked)) {
            return false;
        }
        isChecked = isEditedChecked;
        return true;
    }

    bool ImGuiDebugGui::Edit(const char* label, Vector2& value, float speed, float min, float max) {
        const DragRange range = MakeDragRange(min, max);
        float edited[2] = { value.x, value.y };
        if (!ImGui::DragFloat2(label, edited, speed, range.m_min, range.m_max, kNumberFormat, range.m_flags) || !IsFinite(edited)) {
            return false;
        }
        value = Vector2(edited[0], edited[1]);
        return true;
    }

    bool ImGuiDebugGui::Edit(const char* label, Vector3& value, float speed, float min, float max) {
        const DragRange range = MakeDragRange(min, max);
        float edited[3] = { value.x, value.y, value.z };
        if (!ImGui::DragFloat3(label, edited, speed, range.m_min, range.m_max, kNumberFormat, range.m_flags) || !IsFinite(edited)) {
            return false;
        }
        value = Vector3(edited[0], edited[1], edited[2]);
        return true;
    }

    bool ImGuiDebugGui::EditColor(const char* label, Vector3& value) {
        float edited[3] = { value.x, value.y, value.z };
        if (!ImGui::ColorEdit3(label, edited, kColorEditFlags) || !IsFinite(edited)) {
            return false;
        }
        // 範囲の外の値を打つと、ImGui は変わったとみなすが、収めると元の値に戻ることがある。そのときは変えていないので false にする
        const Vector3 clamped(ClampColor(edited[0]), ClampColor(edited[1]), ClampColor(edited[2]));
        if (clamped == value) {
            return false;
        }
        value = clamped;
        return true;
    }

    bool ImGuiDebugGui::EditColor(const char* label, Vector4& value) {
        Vector3 rgb(value.x, value.y, value.z);
        if (!EditColor(label, rgb)) {
            return false;
        }
        // アルファは色の欄では直さない（描くかどうか、描くパス、切り抜きに使うので、別の欄で直す）ので、出さずにそのまま残す
        value = Vector4(rgb.x, rgb.y, rgb.z, value.w);
        return true;
    }

    bool ImGuiDebugGui::EditAngle(const char* label, float& radians, float speedDegrees, float minDegrees, float maxDegrees) {
        const DragRange range = MakeDragRange(minDegrees, maxDegrees);
        float degrees = Math::ToDegrees(radians);
        // 単位を欄の中に出す（ImGui の書式は、数の後ろに文字を付けてよく、打つときは数だけを読む）
        const char* format = SelectDebugText(m_language, "%.2f 度", "%.2f deg");
        if (!ImGui::DragFloat(label, &degrees, speedDegrees, range.m_min, range.m_max, format, range.m_flags) || !std::isfinite(degrees)) {
            return false;
        }
        radians = Math::ToRadians(degrees);
        return true;
    }

    bool ImGuiDebugGui::EditChoice(const char* label, int& index, std::span<const char* const> items) {
        ENGINE_ASSERT(!items.empty(), "EditChoice needs at least one item.");
        if (items.empty()) {
            return false;
        }
        int edited = index;
        if (!ImGui::Combo(label, &edited, items.data(), static_cast<int>(items.size())) || edited == index) {
            return false;
        }
        index = edited;
        return true;
    }

    void ImGuiDebugGui::ShowValue(const char* label, int value) { ImGui::LabelText(label, "%d", value); }

    void ImGuiDebugGui::ShowText(const char* text) { ImGui::TextDisabled("%s", text); }

    bool ImGuiDebugGui::Button(const char* label) { return ImGui::Button(label); }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
