#pragma once

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    class DebugImGuiSystem;
    class EditorIcons;

    /// @brief ログの窓（「ログ###Log」。8c-1）。Logger の溜め（Logger::CopyHistorySince）を毎フレーム写して出す。Application が持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。既定の配置では真ん中の下（資産の窓とタブで並ぶ。DebugImGuiSystem::RegisterDefaultDock）。
    ///        溜めは窓を作る前の行（起動の初め）から残っているので、最初の Show で起動からの行が出る（溜めの容量の Logger::kHistoryCapacity 行まで）。
    ///        上の帯の印（Info / Warn / Error。8c-2c）で、重大度ごとに出すかを切り替え（保存しない）、印の横の数（「消す」からの行の数）を見て、「消す」で窓の行を空にする
    ///        （溜めは消さない。消した後は新しい行だけを出す）。新しい行が来たら一番下へ送る（上へ巻き戻している間は送らない）。
    ///        行は選べる（ImGui の複数選択。クリック、Shift + クリックで範囲、Ctrl + クリックで足し外し、行からのドラッグで囲む、Ctrl + A で出している行の全部。
    ///        行の無い所のクリックで外す。8c-1 の ⑥）。選んだ行は連番で覚える（絞りを変えても、古い行を捨てても、ほかの行に移らない）。
    ///        Ctrl + C と右クリックのメニューの「選んだ行をコピー」は、出している行（重大度で絞った後）のうち選んだ行を、上の帯と右クリックのメニューの「全部コピー」は
    ///        出している行の全部を、Logger が出力の窓に出す行と同じ形（「[Warn] 発生元: 文言」）で、1 行ずつクリップボードに入れる（改行は LF）。
    ///        行の所にフォーカスがあって Ctrl を押している間は、次のフレームからキーをゲームに渡さない（Ctrl + C の C と Ctrl + A の A がゲームの操作に届かないように）。
    ///        毎フレーム、AssetDebugPanel::Show の後に Application が Show を呼ぶ（窓を出さない間も行を写して数える）。
    class LogPanel final {
    public:
        /// @brief 窓の ID（題名の ### の後ろ。imgui.ini の窓の名前と、既定の配置で窓を置くときの名前）。
        static constexpr const char* kWindowId = "Log";

        /// @param imGuiSystem 言語を読み、窓の既定の場所を登録する（借用。自分より長く生きる）
        /// @param icons       上の帯の印の絵（借用。自分より長く生きる。8c-2c）
        LogPanel(DebugImGuiSystem& imGuiSystem, const EditorIcons& icons);
        LogPanel(const LogPanel&) = delete;
        LogPanel& operator=(const LogPanel&) = delete;

        /// @brief 新しい行を溜めから写し、窓を出す（窓を消している間は、写して数えるだけ）。
        void Show();

        /// @brief 窓を出すか（メニューの帯の「窓 > ログの窓」と、窓の × で切り替える。エンジン化の E0b）。
        void SetEnabled(bool isEnabled) { m_isEnabled = isEnabled; }
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

        /// @brief 窓を出さずに、新しい行を溜めから写して数えるだけにする（Game の窓の最大表示の間。溜めの容量を越えて取りこぼさないように、毎フレーム呼ぶ）。
        void CollectWithoutWindow();

    private:
        /// @brief 溜めから新しい行を写して数え、窓に持つ行を溜めの容量までにする（古い行から捨てる。捨てた行の選択も外す）。
        /// @return 新しい行があったか
        bool CopyNewEntries();
        /// @brief 出す行（重大度で絞った後）の、m_entries の中の番号を作り直す。
        void CollectShownEntries();
        /// @brief 上の帯の、重大度 1 つの印（押すと、その重大度の行を出す・隠すを替える）と、その横の数を出す（8c-2c）。
        /// @param count 「消す」からの、その重大度の行の数
        void ShowLevelToggle(LogLevel level, std::size_t count, DebugLanguage language);
        /// @brief 行の所（選べる行、Ctrl + C、右クリックのメニュー）を出す。Show が行の子の窓の中で呼ぶ。
        /// @param hasNewEntries このフレームに新しい行が来たか（一番下にいたら送る）
        void ShowLines(bool hasNewEntries, DebugLanguage language);
        /// @brief 出している行のうち、選んだ行（isSelectedOnly）か全部を、1 行ずつクリップボードに入れ、「コピーした」を出すように覚える。入れる行が無ければ何もしない。
        void CopyToClipboard(bool isSelectedOnly);
        /// @brief 出している行に、選んだ行があるか。
        [[nodiscard]] bool HasShownSelection() const;

        const DebugImGuiSystem* m_imGuiSystem = nullptr;           ///< 借用（言語）
        const EditorIcons* m_icons = nullptr;                      ///< 借用（上の帯の印の絵。8c-2c）
        std::vector<LogEntry> m_entries;                           ///< 窓に持つ行（古い順。Logger::kHistoryCapacity 行まで）
        std::vector<std::size_t> m_shownIndices;                   ///< 出す行（重大度で絞った後）の、m_entries の中の番号（毎フレーム作り直す。行の選択の番号の元）
        std::set<std::uint64_t> m_selectedSequences;               ///< 選んだ行の連番（捨てた行と「消す」で消した行は外す）
        std::uint64_t m_lastSequence = 0;                          ///< 溜めから写した最後の連番
        std::array<bool, 3> m_isLevelShown = { true, true, true }; ///< 重大度（Info、Warn、Error の順）ごとに出すか
        std::size_t m_infoCount = 0;                               ///< 「消す」からの Info の行の数（8c-2c）
        std::size_t m_warnCount = 0;                               ///< 「消す」からの Warn の行の数
        std::size_t m_errorCount = 0;                              ///< 「消す」からの Error の行の数
        bool m_isEnabled = true;                                   ///< 窓を出すか（起動時は出す）
        bool m_hasUnshownNewEntries = false;                       ///< 窓を出さずに写した新しい行があるか（CollectWithoutWindow。次の Show が、新しい行として扱う）
        double m_lastCopyTime = -1.0;                              ///< 最後にコピーした時刻（ImGui::GetTime。「コピーした」を出す間に使う。負は無し）
        std::size_t m_lastCopyLineCount = 0;                       ///< 最後にコピーした行の数
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
