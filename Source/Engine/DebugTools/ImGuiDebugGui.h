#pragma once

#if ENGINE_DEBUG_TOOLS

#include <span>

#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    /// @brief IDebugGui を ImGui の部品で出す実装。SceneDebugPanel が、インスペクターの窓の中で、Component ごとに PushID してから使う。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。ImGui のフレームの中、窓の Begin と End の間でだけ使う。持つのは言語だけ。
    ///        既定の引数は IDebugGui の宣言にだけあるので、IDebugGui& を通して呼ぶ。各関数の決まりは IDebugGui に書いてある。
    ///        ImGui の型はヘッダに出さない。
    class ImGuiDebugGui final : public IDebugGui {
    public:
        /// @param language 表示に使う言語
        explicit ImGuiDebugGui(DebugLanguage language) : m_language(language) {}

        /// @brief 表示に使う言語。
        [[nodiscard]] DebugLanguage GetLanguage() const override { return m_language; }

        /// @brief 数の欄（DragFloat）。
        bool Edit(const char* label, float& value, float speed, float min, float max) override;

        /// @brief チェックボックス（Checkbox）。
        bool Edit(const char* label, bool& isChecked) override;

        /// @brief 2 つの数の欄（DragFloat2）。
        bool Edit(const char* label, Vector2& value, float speed, float min, float max) override;

        /// @brief 3 つの数の欄（DragFloat3）。
        bool Edit(const char* label, Vector3& value, float speed, float min, float max) override;

        /// @brief 色の欄（ColorEdit3。表示を RGB の 0〜1 に固定する）。
        bool EditColor(const char* label, Vector3& value) override;

        /// @brief 色の欄（ColorEdit3 で RGB だけを出す）。
        bool EditColor(const char* label, Vector4& value) override;

        /// @brief 角度の欄（DragFloat を度で出す）。
        bool EditAngle(const char* label, float& radians, float speedDegrees, float minDegrees, float maxDegrees) override;

        /// @brief 選択肢の欄（Combo）。
        bool EditChoice(const char* label, int& index, std::span<const char* const> items) override;

        /// @brief 読むだけの数（LabelText）。
        void ShowValue(const char* label, int value) override;

        /// @brief 読むだけの文（TextDisabled）。
        void ShowText(const char* text) override;
        bool Button(const char* label) override;

    private:
        DebugLanguage m_language = DebugLanguage::English; ///< 表示に使う言語
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
