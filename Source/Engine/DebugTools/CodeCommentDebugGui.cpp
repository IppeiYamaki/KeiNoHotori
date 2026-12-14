#include "Engine/DebugTools/CodeCommentDebugGui.h"

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <string_view>

#include "Engine/Utility/CodeLiteral.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    namespace {
        /// @brief 「<ラベル> = <値>」の文を作る。ラベルの ## から後ろ（ImGui の ID の部分）は外す。
        /// @param label ラベル
        /// @param value 値の文字
        /// @return 文
        [[nodiscard]] std::string MakeComment(const char* label, std::string_view value) {
            const std::string_view text(label);
            std::string comment(text.substr(0, text.find("##")));
            comment += " = ";
            comment += value;
            return comment;
        }
    } // namespace

    bool CodeCommentDebugGui::Edit(const char* label, float& value, [[maybe_unused]] float speed, [[maybe_unused]] float min, [[maybe_unused]] float max) {
        m_comments.push_back(MakeComment(label, ToCodeLiteral(value)));
        return false;
    }

    bool CodeCommentDebugGui::Edit(const char* label, bool& isChecked) {
        m_comments.push_back(MakeComment(label, ToCodeLiteral(isChecked)));
        return false;
    }

    bool CodeCommentDebugGui::Edit(const char* label, Vector2& value, [[maybe_unused]] float speed, [[maybe_unused]] float min, [[maybe_unused]] float max) {
        m_comments.push_back(MakeComment(label, ToCodeLiteral(value)));
        return false;
    }

    bool CodeCommentDebugGui::Edit(const char* label, Vector3& value, [[maybe_unused]] float speed, [[maybe_unused]] float min, [[maybe_unused]] float max) {
        m_comments.push_back(MakeComment(label, ToCodeLiteral(value)));
        return false;
    }

    bool CodeCommentDebugGui::EditColor(const char* label, Vector3& value) {
        m_comments.push_back(MakeComment(label, ToCodeLiteral(value)));
        return false;
    }

    bool CodeCommentDebugGui::EditColor(const char* label, Vector4& value) {
        m_comments.push_back(MakeComment(label, ToCodeLiteral(value)));
        return false;
    }

    bool CodeCommentDebugGui::EditAngle(const char* label, float& radians, [[maybe_unused]] float speedDegrees, [[maybe_unused]] float minDegrees, [[maybe_unused]] float maxDegrees) {
        m_comments.push_back(MakeComment(label, ToAngleCodeLiteral(radians)));
        return false;
    }

    bool CodeCommentDebugGui::EditChoice(const char* label, int& index, std::span<const char* const> items) {
        // int は ToCodeLiteral に渡さない（あいまいな呼び出しになる。CodeLiteral.h の bool の版の注釈）
        std::string value = std::to_string(index);
        if (index >= 0 && static_cast<std::size_t>(index) < items.size()) {
            value += "（";
            value += items[static_cast<std::size_t>(index)];
            value += "）";
        }
        m_comments.push_back(MakeComment(label, value));
        return false;
    }

    void CodeCommentDebugGui::ShowValue(const char* label, int value) { m_comments.push_back(MakeComment(label, std::to_string(value) + "（読むだけ）")); }

    void CodeCommentDebugGui::ShowText(const char* text) { m_comments.emplace_back(text); }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
