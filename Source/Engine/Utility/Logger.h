#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#if ENGINE_DEBUG_TOOLS
#include <vector>
#endif

namespace Engine {
    /// @brief ログの重大度。
    enum class LogLevel {
        Info,
        Warn,
        Error,
    };

#if ENGINE_DEBUG_TOOLS
    /// @brief 溜めたログの 1 行（Logger::CopyHistorySince が写す。ログの窓が読む。8c-1）。
    struct LogEntry {
        std::uint64_t m_sequence = 0;      ///< 連番（1 から。Write のたびに 1 つ進む。溢れて捨てた行の番号は飛ぶ）
        LogLevel m_level = LogLevel::Info; ///< 重大度
        std::string m_text;                ///< 「発生元: 文言」（接頭辞と改行は付けない。UTF-8）
    };
#endif

    /// @brief ログのファイルの設定（Logger::OpenFile。9e4b）。
    struct LogFileSettings {
        std::uint64_t m_maxBytes = 1u << 20; ///< 1 回の起動で書く大きさの上限（バイト。超える行は書かず、閉じるときに書かなかった行の数を書く）
        std::wstring m_userProfileDirectory; ///< ファイルに書く行の中で、このホームのフォルダを %USERPROFILE% の字に置き換える（空なら環境変数 USERPROFILE の値）
    };

    /// @brief ログを出力する static なクラス（static な状態を持つのは Time と Logger だけ。FW12-ARC-006）。
    /// @note  呼び出すときは ENGINE_LOG_INFO などのマクロを使い、発生元の関数名を自動で入れる（CPP-ERR-002）。
    ///        どのスレッドから Write を呼んでもよい（1 行を作ってから OutputDebugStringW に 1 回で渡すので、ほかのスレッドの行と混ざらない。
    ///        OutputDebugStringW には鍵を使わない）。
    ///        ワーカーの影の束の UploadRing、デバッグレイヤーのコールバック、裏読みの働き手（Error を出す。8e の ②）からも呼ばれる。
    ///        ENGINE_DEBUG_TOOLS のときは、出した行を新しい方から kHistoryCapacity 行だけ溜める（ログの窓が読む。8c-1）。溜めは鍵（mutex）で守る（溜めの鍵。ログのファイルの鍵は別）。
    ///        溜めは Logger.cpp と別の LoggerHistory.cpp に置く（Tests12 は Logger.cpp を自分の Write に置き換えるので、溜めは両方の Write から足す）。
    ///        ログのファイル（9e4b）: OpenFile の後は、Warn と Error の行を、時刻を付けてファイル（log.txt）にも書く（Info は書かない。頭の機器の情報は
    ///        WriteWithFile で書く）。ファイルの部分は LoggerFile.cpp に置く（溜めと同じ訳。鍵はファイルの物を別に持ち、Info の道は鍵を取らない）。
    class Logger final {
    public:
        Logger() = delete;

        /// @brief ログのファイルの名前（OpenFile の folder の下）と、前の回の控えの名前。
        static constexpr std::wstring_view kLogFileName = L"log.txt";
        static constexpr std::wstring_view kPreviousLogFileName = L"log.old.txt";
        /// @brief 開く前に出た Warn と Error を溜めて、開いたときに書く行の数の上限（超えた行は数だけ書く）。
        static constexpr std::size_t kMaxPendingFileLines = 64;

        /// @brief ログのファイルを開く（9e4b。Application::Initialize の頭が、利用者のフォルダで呼ぶ）。前の回の log.txt を log.old.txt に置き換えて
        ///        （1 世代の控え）、新しい log.txt を始め、開く前に溜めた行を書く。開いていれば、閉じてから開き直す。
        /// @param folder   置くフォルダ（無ければ作る）
        /// @param settings 大きさの上限と、置き換えるホームのフォルダ（%USERPROFILE%）
        /// @return 開けたら true。開けなければ（書けないフォルダ、ほかの起動中の物が掴んでいる）Warn を 1 行出し、ファイルなしで続ける（false）
        /// @note  行の形は「21:03:04.123 [Warn] 発生元: 文言」（時刻はファイルの行にだけ付ける）。UTF-8（BOM なし）、改行は CRLF。行の中のホームのフォルダ
        ///        （C:\Users\<名前>）は %USERPROFILE% の字に置き換える（\ と / を同じと見て、英字の大小を問わない。直後がフォルダの名前の続きなら置き換えない）。主のスレッドから呼ぶ（行を足すのは、どのスレッドからでもよい）。
        static bool OpenFile(std::wstring_view folder, const LogFileSettings& settings = {});

        /// @brief ログのファイルを閉じる（上限で書かなかった行があれば、その数を 1 行書いてから。何度呼んでもよい。Application::Finalize の終わり）。
        ///        閉じた後の Warn と Error は、次の OpenFile まで kMaxPendingFileLines 行だけ溜める。
        static void CloseFile();

        /// @brief Write と同じく 1 行を出し、Info でもファイルに書く（頭の機器の情報など、Info でもファイルに残す行。9e4b）。
        static void WriteWithFile(LogLevel level, std::string_view origin, std::string_view message);

        /// @brief 落ちたときの 1 行を、[Error] でファイルと OutputDebugString に書く（9e4b。CrashLog が呼ぶ）。ヒープを使わず、ファイルの鍵は試しに取るだけで、
        ///        取れなければ（落ちた所で持っていた）ファイルには書かない。発生元は 64 バイト、文言は 400 バイトで切る（1 行は 489 バイトまで）。
        static void WriteCrashLine(std::string_view origin, std::string_view message) noexcept;

        /// @brief 1 行を出力する（OutputDebugStringW。確かめの道具 app_log.py は DBWIN で読む）。ENGINE_DEBUG_TOOLS のときは溜めにも足す。
        /// @param level   重大度
        /// @param origin  発生元（Class::Function）
        /// @param message 文言（英語。UTF-8）
        static void Write(LogLevel level, std::string_view origin, std::string_view message);

    private:
        /// @brief 1 行をログのファイルに足す（開く前なら溜める。Write が Warn と Error で呼ぶ。Tests12 の Write の置き換えも呼べる。どのスレッドからでもよい）。
        static void AppendFile(LogLevel level, std::string_view origin, std::string_view message);

    public:
#if ENGINE_DEBUG_TOOLS
        /// @brief 溜める行の数（溢れたら古い行から捨てる。8c-1）。
        static constexpr std::size_t kHistoryCapacity = 1000;

        /// @brief 溜めた行のうち、連番が sequence より後の行を、古い順に outEntries の後ろに足す（ログの窓が毎フレーム呼ぶ。8c-1）。
        /// @param sequence   前に読んだ最後の連番（初めては 0）
        /// @param outEntries 足す先（中身は消さない）
        /// @return 溜めた最後の行の連番（まだ 1 行も無ければ 0）。次に呼ぶときの sequence に渡す
        /// @note  溢れて捨てた行は足さない（連番が飛ぶ）。鍵を取って写すので、どのスレッドから呼んでもよい。
        static std::uint64_t CopyHistorySince(std::uint64_t sequence, std::vector<LogEntry>& outEntries);

    private:
        /// @brief 1 行を溜める（Write が呼ぶ。Tests12 の Write の置き換えも呼ぶ。どのスレッドからでもよい）。
        static void AppendHistory(LogLevel level, std::string_view origin, std::string_view message);
#endif
    };
} // namespace Engine

#define ENGINE_LOG_INFO(message) ::Engine::Logger::Write(::Engine::LogLevel::Info, __FUNCTION__, (message))
#define ENGINE_LOG_WARN(message) ::Engine::Logger::Write(::Engine::LogLevel::Warn, __FUNCTION__, (message))
#define ENGINE_LOG_ERROR(message) ::Engine::Logger::Write(::Engine::LogLevel::Error, __FUNCTION__, (message))
// Info でもログのファイルに書く行（起動のときの機器の情報など。9e4b）
#define ENGINE_LOG_INFO_TO_FILE(message) ::Engine::Logger::WriteWithFile(::Engine::LogLevel::Info, __FUNCTION__, (message))
