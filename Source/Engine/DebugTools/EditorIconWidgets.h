#pragma once

#if ENGINE_DEBUG_TOOLS

#include "Engine/DebugTools/EditorIcons.h"

namespace Engine {
    /// @brief 印のボタンの見え方（8c-2c）。
    struct EditorIconButtonOptions {
        bool m_isSelected = false; ///< 選んでいる印か（地を ImGui の ButtonActive の色にし、印を白で出す。選んでいない印は明るい灰）
        bool m_isEnabled = true;   ///< 押せるか（押せなければ BeginDisabled で暗く出す。説明は出す）
    };

    /// @brief 印のボタン（ImGui::ImageButton。ImGui のフレームと窓の中で呼ぶ）。印が読めていなければ、fallbackLabel の文字のボタンにする。
    /// @param icons         アイコンのテクスチャ
    /// @param id            部品の ID（英語。言語で変えない。FW12-DBG-002）
    /// @param icon          出す印
    /// @param fallbackLabel 印が無いときのボタンの文字（言語で選んだ文）
    /// @param tooltip       マウスを乗せたときの説明（言語で選んだ文。押せないときも出す。nullptr なら出さない）
    /// @return 押されたフレームに true
    bool EditorIconButton(const EditorIcons& icons, const char* id, EditorIcon icon, const char* fallbackLabel, const char* tooltip, const EditorIconButtonOptions& options = {});

    /// @brief 押せない印を、今の行に出す（白の印に色を掛ける）。
    /// @return 出したら true（印が読めていなければ何も出さずに false）
    bool EditorIconImage(const EditorIcons& icons, EditorIcon icon, float red, float green, float blue, float alpha);

    /// @brief 印を描く 1 辺の画素（EditorIcons::kIconSize に、Debug の画面の倍率（style.FontScaleDpi）を掛けた物。8d）。
    [[nodiscard]] float GetEditorIconSize();

    /// @brief 印のボタンの 1 辺（印の大きさに ImGui の枠の余白を足した物。帯の並べ方に使う）。
    [[nodiscard]] float GetEditorIconButtonWidth();
    [[nodiscard]] float GetEditorIconButtonHeight();
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
