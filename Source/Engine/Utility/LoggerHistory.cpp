// Logger の溜め（ENGINE_DEBUG_TOOLS のときだけ。8c-1 の ④）。Logger.cpp と分けて置く（Tests12 は Logger.cpp を自分の Write に置き換えるが、
// この .cpp はビルドするので、どちらの Write からも同じ溜めに足せる）。

#include "Engine/Utility/Logger.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <mutex>
#include <utility>

namespace Engine {
    namespace {
        /// @brief 溜めの環状の列（kHistoryCapacity 行）と鍵。
        struct LogHistory {
            std::mutex m_mutex;
            std::array<LogEntry, Logger::kHistoryCapacity> m_entries{}; ///< 環状の列（m_lastSequence の行が、番号 (m_lastSequence - 1) % 容量 に入る）
            std::uint64_t m_lastSequence = 0;                           ///< 最後に溜めた行の連番（0 はまだ無い）
        };

        /// @brief 溜め（初めて呼んだときに作る関数の中の static。Tests12 の T13Logger と同じ形）。
        /// @note  プロセスの終わりの static の破棄の後に Write を呼ぶ物は無い前提（Engine の物は Application が WinMain の中で壊し、ワーカーのスレッドと裏読みの働き手（8e。AssetManager::Finalize が止める）も止めてある）。
        LogHistory& GetHistory() {
            static LogHistory history;
            return history;
        }
    } // namespace

    void Logger::AppendHistory(LogLevel level, std::string_view origin, std::string_view message) {
        LogHistory& history = GetHistory();
        std::string text;
        text.reserve(origin.size() + message.size() + 2);
        text += origin;
        text += ": ";
        text += message;
        const std::lock_guard<std::mutex> lock(history.m_mutex);
        const std::uint64_t sequence = history.m_lastSequence + 1;
        LogEntry& entry = history.m_entries[static_cast<std::size_t>((sequence - 1) % kHistoryCapacity)];
        entry.m_sequence = sequence;
        entry.m_level = level;
        entry.m_text = std::move(text);
        history.m_lastSequence = sequence;
    }

    std::uint64_t Logger::CopyHistorySince(std::uint64_t sequence, std::vector<LogEntry>& outEntries) {
        LogHistory& history = GetHistory();
        const std::lock_guard<std::mutex> lock(history.m_mutex);
        const std::uint64_t last = history.m_lastSequence;
        // 溜めに残っている一番古い行（溢れた後は、最後の行から容量の分だけ前）
        const std::uint64_t oldest = last > kHistoryCapacity ? last - kHistoryCapacity + 1 : 1;
        for (std::uint64_t current = std::max(sequence + 1, oldest); current <= last; ++current) {
            outEntries.push_back(history.m_entries[static_cast<std::size_t>((current - 1) % kHistoryCapacity)]);
        }
        return last;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
