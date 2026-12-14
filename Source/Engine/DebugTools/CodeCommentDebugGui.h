#pragma once

#if ENGINE_DEBUG_TOOLS

#include <span>
#include <string>
#include <vector>

#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    /// @brief 欄を窓に出さずに、ラベルと値を「<ラベル> = <C++ のリテラル>」の文にする IDebugGui の実装。
    ///        BuildDebugCode が空の束を返す Component の値を、コピーのコメントにするのに使う（SceneDebugPanel が使う）。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある。ImGui を使わない。欄の関数はいつも false を返し、値に触らない（FW12-DBG-003）。
    ///        言語はいつも English にする（コピーの文字を UI の言語で変えないため）。ラベルは ## から後ろを外す。
    ///        既定の引数は IDebugGui の宣言にだけあるので、IDebugGui& を通して呼ぶ。
    class CodeCommentDebugGui final : public IDebugGui {
    public:
        /// @brief 表示に使う言語（いつも English）。
        [[nodiscard]] DebugLanguage GetLanguage() const override { return DebugLanguage::English; }

        /// @brief 数の欄を「<ラベル> = <float のリテラル>」の文にする。
        bool Edit(const char* label, float& value, float speed, float min, float max) override;

        /// @brief チェックボックスを「<ラベル> = true / false」の文にする。
        bool Edit(const char* label, bool& isChecked) override;

        /// @brief 2 つの数の欄を「<ラベル> = Engine::Vector2(...)」の文にする。
        bool Edit(const char* label, Vector2& value, float speed, float min, float max) override;

        /// @brief 3 つの数の欄を「<ラベル> = Engine::Vector3(...)」の文にする。
        bool Edit(const char* label, Vector3& value, float speed, float min, float max) override;

        /// @brief 色の欄を「<ラベル> = Engine::Vector3(...)」の文にする。
        bool EditColor(const char* label, Vector3& value) override;

        /// @brief 色の欄を「<ラベル> = Engine::Vector4(...)」の文にする（欄に出さない A も書く）。
        bool EditColor(const char* label, Vector4& value) override;

        /// @brief 角度の欄を「<ラベル> = <角度の式>」の文にする（ToAngleCodeLiteral）。
        bool EditAngle(const char* label, float& radians, float speedDegrees, float minDegrees, float maxDegrees) override;

        /// @brief 選択肢の欄を「<ラベル> = <番号>（<項目の文字>）」の文にする（番号が範囲の外なら番号だけ）。
        bool EditChoice(const char* label, int& index, std::span<const char* const> items) override;

        /// @brief 読むだけの数を「<ラベル> = <数>（読むだけ）」の文にする。
        void ShowValue(const char* label, int value) override;

        /// @brief 読むだけの文を、そのまま文にする。
        void ShowText(const char* text) override;

        /// @brief 書いた文（欄の関数を呼んだ順）。
        [[nodiscard]] const std::vector<std::string>& GetComments() const { return m_comments; }

    private:
        std::vector<std::string> m_comments; ///< 「<ラベル> = <リテラル>」の文
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
