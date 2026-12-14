#pragma once

#if ENGINE_DEBUG_TOOLS

namespace Engine {
    /// @brief デバッグ表示（自分で書く ImGui の窓）の言語。ログと ImGui のデモの窓は、いつも英語。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。ImGui に頼らないので、Scene からも使える。
    enum class DebugLanguage {
        Japanese, ///< 日本語（日本語のフォントを読めたときだけ使える）
        English,  ///< 英語
    };

    /// @brief 言語に合う文字を選ぶ。
    /// @param language 表示に使う言語
    /// @param japanese 日本語の文字（文字列リテラル）
    /// @param english  英語の文字（文字列リテラル）
    /// @return 選んだ方のポインタ（受け取ったポインタのどちらか。確保しない）
    /// @note  ラベルと窓の題名は、日本語を "<日本語>###<英語>"、英語を "<英語>" と書く（FW12-DBG-002。ImGui の ID が ### の後ろの英語になり、
    ///        切り替えても窓の配置、開閉、imgui.ini の名前が変わらない）。Text などの地の文には ### を付けない（そのまま画面に出る）。
    ///        ImGui に null 終端のまま渡すので、std::string_view ではなく const char* で受ける（CPP-CON-007 から外れる理由）。
    [[nodiscard]] constexpr const char* SelectDebugText(DebugLanguage language, const char* japanese, const char* english) {
        return language == DebugLanguage::Japanese ? japanese : english;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
