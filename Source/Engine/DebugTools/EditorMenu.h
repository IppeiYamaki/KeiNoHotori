#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    /// @brief メニューの帯の一番上のメニュー（帯に並ぶ順。Unity と同じ順。中身のあるメニューだけを帯に出す。エンジン化の E0b の問 M3 の A）。
    enum class EditorMenuKind : std::uint8_t {
        File,       ///< ファイル（終わる。Scene の開く・保存はエンジン化の E2）
        Edit,       ///< 編集（元に戻すなどはエンジン化の E3）
        Assets,     ///< 資産
        GameObject, ///< GameObject（物を作るのはエンジン化の E3）
        Component,  ///< Component（足すのはエンジン化の E3）
        Window,     ///< 窓（窓の出し入れ、配置、言語）
        Help,       ///< ヘルプ（この版について、README を開く）
    };

    /// @brief 一番上のメニューの数（EditorMenuKind の値は 0 から続く）。
    inline constexpr std::size_t kEditorMenuKindCount = static_cast<std::size_t>(EditorMenuKind::Help) + 1;

    /// @brief メニューの項目 1 つ（EditorMenu::AddItem に渡す）。
    /// @note  表示の名前は FW12-DBG-002 の形にする（日本語の表示は "<m_label>###<m_labelEnglish>"、英語の表示は m_labelEnglish）。ImGui の ID は英語の名前。
    struct EditorMenuItem final {
        EditorMenuKind m_menu = EditorMenuKind::Window; ///< 入れる一番上のメニュー
        std::string m_subMenu;                          ///< 入れる下のメニューの日本語の名前（空なら一番上のメニューに直に並べる）
        std::string m_subMenuEnglish;                   ///< 下のメニューの英語の名前（ID。同じ下のメニューの項目は同じ名前にする）
        std::string m_label;                            ///< 日本語の名前（m_showContents を使う項目では使わない）
        std::string m_labelEnglish;                     ///< 英語の名前（ID）
        std::string m_shortcut;                         ///< 近道のキーの文字（出すだけ。キーを読むのは項目の持ち主。例 "Ctrl+S"）
        int m_order = 0;                                ///< メニューの中の並び（小さい順。同じ値は足した順）
        bool m_hasSeparatorBefore = false;              ///< 前に区切りの線を引く
        std::function<void()> m_onSelected;             ///< 押したとき
        std::function<bool()> m_isChecked;              ///< チェックの印（無ければ印を出さない）
        std::function<bool()> m_isEnabled;              ///< 押せるか（無ければいつも押せる）
        std::function<void(DebugLanguage)> m_showContents; ///< 項目の代わりに、中身を自分で出す（配置の一覧のような、数の変わる項目。ImGui::MenuItem を呼ぶ）
    };

    /// @brief エディターのメニューの帯（Unity の File・Edit・Assets・GameObject・Component・Window・Help）。項目は登録の口で足す（エンジン化の E0b）。
    /// @note  DebugImGuiSystem が持ち、NewFrame で、一番上の帯（▷ □）の前に出す（ImGui は先に作った帯を上に積む）。Engine の窓は Application が、
    ///        Game の窓と道具は IGame::OnInitialize で、GetEditorMenu().AddItem で足す（E0b の問 M5 の A）。窓ごとに ImGui::BeginMainMenuBar を呼ばない。
    ///        押したときの関数は、メニューの帯を出す所（DebugImGuiSystem::NewFrame。フレームの頭）で呼ぶ。
    class EditorMenu final {
    public:
        /// @brief 項目を足す（並びは m_menu、下のメニュー、m_order の順。同じ値は足した順）。
        void AddItem(EditorMenuItem item);

        /// @brief その一番上のメニューに項目があるか（項目の無いメニューは帯に出さない）。
        [[nodiscard]] bool HasItems(EditorMenuKind menu) const;

        /// @brief 足した項目（並べた順。試しに使う）。
        [[nodiscard]] const std::vector<EditorMenuItem>& GetItems() const { return m_items; }

        /// @brief メニューの帯を出し、押した項目の関数を呼ぶ（ImGui のフレームの中で、1 フレームに 1 回）。
        void Show(DebugLanguage language);

        /// @brief 帯の右の端に出す文字を作る関数（今の場面の名前と、保存していない変更の *。エンジン化の E2 ⑤。無ければ出さない）。
        void SetStatusTextSource(std::function<std::string(DebugLanguage)> source) { m_statusTextSource = std::move(source); }

        /// @brief 帯の右の端の文字の前に出すボタン（label が空の文字を返す間は出さない。プレハブの編集の場面の「Scene に戻る」。エンジン化の E2 ⑥）。
        void SetStatusButton(std::function<std::string(DebugLanguage)> label, std::function<void()> onPressed) {
            m_statusButtonLabel = std::move(label);
            m_onStatusButton = std::move(onPressed);
        }

    private:
        /// @brief 一番上のメニュー 1 つの中身を出す。
        void ShowMenu(EditorMenuKind menu, DebugLanguage language);

        /// @brief 項目 1 つを出す（押したら m_onSelected を呼ぶ）。
        static void ShowItem(const EditorMenuItem& item, DebugLanguage language);

        std::vector<EditorMenuItem> m_items; ///< 並べた順（AddItem が入れる所を決める）
        std::function<std::string(DebugLanguage)> m_statusTextSource; ///< 帯の右の端の文字（SetStatusTextSource）
        std::function<std::string(DebugLanguage)> m_statusButtonLabel; ///< 帯の右のボタンの文字（SetStatusButton）
        std::function<void()> m_onStatusButton;                         ///< そのボタンを押したとき
    };

    /// @brief 一番上のメニューの名前（FW12-DBG-002 の形。ImGui の ID は英語の名前）。
    [[nodiscard]] const char* GetEditorMenuLabel(EditorMenuKind menu, DebugLanguage language);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
