// Logger のログのファイル（9e4b の b②）。Logger.cpp と分けて置く（Tests12 は Logger.cpp を自分の Write に置き換えるが、この .cpp はビルドするので、
// ファイルの部分を Tests12 で確かめられる。LoggerHistory.cpp と同じ形）。

#include "Engine/Utility/Logger.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <Windows.h>

#include "Engine/Utility/FileWrite.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief 上限の内に、上限に着いた行と閉じるときの数の行のために残す大きさ（バイト）。
        constexpr std::uint64_t kReservedFileBytes = 512;

        /// @brief 置き換えたホームのフォルダ（%USERPROFILE%。C:\Users\<名前>）の代わりに書く字。
        constexpr std::string_view kUserProfileToken = "%USERPROFILE%";

        /// @brief ファイルの状態と鍵。
        struct LogFileState {
            std::mutex m_mutex;
            AppendOnlyFile m_file;                   ///< 開いていなければ閉じた物
            std::uint64_t m_maxBytes = 0;            ///< 1 回の起動で書く上限
            std::uint64_t m_writtenBytes = 0;        ///< 書いた大きさ
            std::uint64_t m_droppedLines = 0;        ///< 上限で書かなかった行の数
            bool m_hasReachedLimit = false;          ///< 上限に着いた行を書いたか
            std::string m_userProfile;               ///< 置き換えるホームのフォルダ（UTF-8。終わりの区切りは外す。空なら置き換えない）
            std::vector<std::string> m_pendingLines; ///< 開く前の行（時刻と改行を付けた物。置き換えは書くときにする）
            std::uint64_t m_droppedPendingLines = 0; ///< 開く前に溜めきれなかった行の数
        };

        /// @brief 状態（初めて呼んだときに作る関数の中の static。LoggerHistory.cpp と同じ形）。
        LogFileState& GetLogFileState() {
            static LogFileState state;
            return state;
        }

        [[nodiscard]] std::string_view ToFilePrefix(LogLevel level) {
            switch (level) {
            case LogLevel::Info:  return "[Info] ";
            case LogLevel::Warn:  return "[Warn] ";
            case LogLevel::Error: return "[Error] ";
            }
            return "[?] ";
        }

        /// @brief 環境変数 USERPROFILE の値（無ければ空）。
        [[nodiscard]] std::wstring GetUserProfileFromEnvironment() {
            const DWORD length = ::GetEnvironmentVariableW(L"USERPROFILE", nullptr, 0);
            if (length == 0) {
                return {};
            }
            std::wstring value(static_cast<std::size_t>(length), L'\0');
            const DWORD written = ::GetEnvironmentVariableW(L"USERPROFILE", value.data(), length);
            value.resize(written < length ? written : 0);
            return value;
        }

        /// @brief 置き換えるホームのフォルダを決める（終わりの区切りを外す。区切りの無い物と短すぎる物（ドライブだけなど）は置き換えない）。
        [[nodiscard]] std::string MakeUserProfilePattern(std::wstring_view folder) {
            std::string pattern = WideToUtf8(folder);
            while (!pattern.empty() && (pattern.back() == '\\' || pattern.back() == '/')) {
                pattern.pop_back();
            }
            const bool hasSeparator = pattern.find_first_of("\\/") != std::string::npos;
            return hasSeparator && pattern.size() > 3 ? pattern : std::string();
        }

        /// @brief パスの 1 字を比べる（\ と / を同じと見て、英字の大小を問わない。UTF-8 の多バイトの字は、そのまま比べる）。
        [[nodiscard]] bool IsSamePathByte(char a, char b) {
            const auto fold = [](char c) {
                if (c == '/') {
                    return '\\';
                }
                return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
            };
            return fold(a) == fold(b);
        }

        /// @brief 一致の直後が、フォルダの名前の続き（英字、数字、- と _、UTF-8 の多バイトの字）でないか（行の終わり、区切り、空白、括弧など）。
        ///        ホームのフォルダが C:\Users\Al のとき、C:\Users\Alice\… を置き換えないため。
        [[nodiscard]] bool IsPathBoundary(std::string_view line, std::size_t index) {
            if (index >= line.size()) {
                return true;
            }
            const auto c = static_cast<unsigned char>(line[index]);
            const bool isNameByte = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c >= 0x80;
            return !isNameByte;
        }

        /// @brief 行の中のホームのフォルダを %USERPROFILE% の字に置き換える（ログの文に利用者の名前を残さない。memo09e の候補 9）。ホームの外のパスは置き換えない。
        void ReplaceUserProfile(std::string& line, std::string_view pattern) {
            if (pattern.empty() || line.size() < pattern.size()) {
                return;
            }
            std::string result;
            bool isReplaced = false;
            std::size_t index = 0;
            while (index < line.size()) {
                if (index + pattern.size() <= line.size() && std::equal(pattern.begin(), pattern.end(), line.begin() + static_cast<std::ptrdiff_t>(index), IsSamePathByte) &&
                    IsPathBoundary(line, index + pattern.size())) {
                    result += kUserProfileToken;
                    index += pattern.size();
                    isReplaced = true;
                    continue;
                }
                result += line[index];
                ++index;
            }
            if (isReplaced) {
                line = std::move(result);
            }
        }

        /// @brief 「時:分:秒.ミリ秒 [Warn] 発生元: 文言」と CRLF の 1 行を作る（時刻は地方時）。
        [[nodiscard]] std::string MakeFileLine(LogLevel level, std::string_view origin, std::string_view message) {
            SYSTEMTIME time{};
            ::GetLocalTime(&time);
            std::string line = std::format("{:02}:{:02}:{:02}.{:03} ", time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);
            line += ToFilePrefix(level);
            line += origin;
            line += ": ";
            line += message;
            line += "\r\n";
            return line;
        }

        /// @brief 1 行をそのまま書く（鍵を取った後。書けなければ閉じ、この後は書かない。Logger の中なので、ログには出さずに OutputDebugString に 1 行だけ）。
        void WriteRawLocked(LogFileState& state, std::string_view line) {
            if (!state.m_file.Append(line)) {
                state.m_file.Close();
                ::OutputDebugStringW(L"[Warn] Logger: the log file could not be written, so further lines are not written to it.\n");
                return;
            }
            state.m_writtenBytes += line.size();
        }

        /// @brief 1 行を、ホームのフォルダを置き換え、上限を見て書く（鍵を取った後。開いているときだけ）。上限に着いた後の行は、短くても書かない（数えるだけ）。
        void WriteLineLocked(LogFileState& state, std::string line) {
            if (state.m_hasReachedLimit) {
                ++state.m_droppedLines;
                return;
            }
            ReplaceUserProfile(line, state.m_userProfile);
            const std::uint64_t limit = state.m_maxBytes > kReservedFileBytes ? state.m_maxBytes - kReservedFileBytes : 0;
            if (state.m_writtenBytes + line.size() > limit) {
                ++state.m_droppedLines;
                if (!state.m_hasReachedLimit) {
                    // 最初の誤りを残す形（同じ Warn が毎フレーム出る誤りも、頭で見つかる）。上限に着いたことを 1 行だけ書く（残した大きさに入る）
                    state.m_hasReachedLimit = true;
                    WriteRawLocked(state, MakeFileLine(LogLevel::Warn, "Logger",
                                              std::format("the log file reached the size limit ({} bytes), so further lines are not written to it (their count is written when it is closed).", state.m_maxBytes)));
                }
                return;
            }
            WriteRawLocked(state, line);
        }
    } // namespace

    bool Logger::OpenFile(std::wstring_view folder, const LogFileSettings& settings) {
        LogFileState& state = GetLogFileState();
        const std::filesystem::path folderPath(folder);
        const std::filesystem::path logPath = folderPath / kLogFileName;
        const std::filesystem::path previousPath = folderPath / kPreviousLogFileName;
        std::string warning; // 鍵を外してから出す（Write がファイルの鍵を取るので、鍵の中では出さない）
        bool isOpened = false;
        {
            const std::lock_guard<std::mutex> lock(state.m_mutex);
            state.m_file.Close();
            std::error_code directoryError;
            std::filesystem::create_directories(folderPath, directoryError);
            std::uint32_t code = 0;
            std::error_code existsError;
            if (std::filesystem::exists(logPath, existsError) && !TryMoveFileReplacing(logPath, previousPath, &code)) {
                // 前の回の物を控えに残せない（ほかの起動中の物が書いている、控えが読み取り専用、ほかの道具が開いているなど）。上書きはしない
                warning = std::format("The log file is not written in this run because the previous {} could not be moved to {} (error {}). Another instance may be running, "
                                      "or a file may be read-only or open in another program.",
                    WideToUtf8(kLogFileName), WideToUtf8(kPreviousLogFileName), code);
            }
            else if (!state.m_file.Open(logPath, &code)) {
                warning = std::format("The log file is not written in this run because {} could not be opened (error {}).", WideToUtf8(kLogFileName), code);
            }
            else {
                state.m_maxBytes = settings.m_maxBytes;
                state.m_writtenBytes = 0;
                state.m_droppedLines = 0;
                state.m_hasReachedLimit = false;
                state.m_userProfile = MakeUserProfilePattern(settings.m_userProfileDirectory.empty() ? GetUserProfileFromEnvironment() : settings.m_userProfileDirectory);
                // 開く前に出た Warn と Error（Main.cpp の利用者のフォルダの Warn など）を先に書く
                for (std::string& line : state.m_pendingLines) {
                    WriteLineLocked(state, std::move(line));
                }
                if (state.m_droppedPendingLines > 0) {
                    WriteLineLocked(state, MakeFileLine(LogLevel::Warn, "Logger", std::format("{} lines before the log file was opened are not written to it.", state.m_droppedPendingLines)));
                }
                isOpened = state.m_file.IsOpen();
            }
            state.m_pendingLines.clear();
            state.m_droppedPendingLines = 0;
        }
        if (!warning.empty()) {
            Write(LogLevel::Warn, "Engine::Logger::OpenFile", warning);
        }
        return isOpened;
    }

    void Logger::CloseFile() {
        LogFileState& state = GetLogFileState();
        const std::lock_guard<std::mutex> lock(state.m_mutex);
        if (state.m_file.IsOpen() && state.m_droppedLines > 0) {
            WriteRawLocked(state, MakeFileLine(LogLevel::Warn, "Logger", std::format("{} lines were not written to the log file because it reached the size limit.", state.m_droppedLines)));
        }
        state.m_file.Close();
        state.m_droppedLines = 0;
        state.m_hasReachedLimit = false;
        state.m_pendingLines.clear();
        state.m_droppedPendingLines = 0;
    }

    void Logger::WriteWithFile(LogLevel level, std::string_view origin, std::string_view message) {
        Write(level, origin, message);
        // Warn と Error は Write がファイルにも書く。Info はここで書く
        if (level == LogLevel::Info) {
            AppendFile(level, origin, message);
        }
    }

    void Logger::WriteCrashLine(std::string_view origin, std::string_view message) noexcept {
        // ヒープを使わない（落ちた所のヒープは壊れているかもしれない）。固定の長さの文字の列に、時刻と [Error] と発生元と文言を詰める
        SYSTEMTIME time{};
        ::GetLocalTime(&time);
        char line[512] = {};
        const int length = std::snprintf(line, sizeof(line), "%02u:%02u:%02u.%03u [Error] %.*s: %.*s\r\n", static_cast<unsigned int>(time.wHour),
            static_cast<unsigned int>(time.wMinute), static_cast<unsigned int>(time.wSecond), static_cast<unsigned int>(time.wMilliseconds),
            static_cast<int>(std::min<std::size_t>(origin.size(), 64)), origin.data(), static_cast<int>(std::min<std::size_t>(message.size(), 400)), message.data());
        if (length <= 0) {
            return;
        }
        const std::size_t written = std::min(static_cast<std::size_t>(length), sizeof(line) - 1);
        // ファイルに先に書く（スタックの溢れで、後の OutputDebugString（中で例外を投げる）がもう一度溢れても、ファイルの 1 行は残るように）
        LogFileState& state = GetLogFileState();
        // 落ちた所でファイルの鍵を持っていたかもしれないので、試しに取るだけ（取れなければ書かない。同じスレッドが持つ std::mutex の try_lock は、規格では
        // 決まっていないが、MSVC の std::mutex は false を返す）
        if (state.m_mutex.try_lock()) {
            if (state.m_file.IsOpen()) {
                (void)state.m_file.Append(std::string_view(line, written));
            }
            state.m_mutex.unlock();
        }
        // OutputDebugString には、時刻を外した形（Write と同じ「[Error] 発生元: 文言」）で出す。ここだけ A 版を明示して呼ぶ（PLT-WIN-005 の例外）:
        // W 版は中で ANSI の写しをヒープに作るので、ヒープが壊れているかもしれない落ちた所では使わない。ASCII でないモジュールの名前は、出力の窓で化ける
        // （ファイルの行は UTF-8 のまま正しい）
        ::OutputDebugStringA(line + 13);
    }

    void Logger::AppendFile(LogLevel level, std::string_view origin, std::string_view message) {
        LogFileState& state = GetLogFileState();
        std::string line = MakeFileLine(level, origin, message); // 鍵の外で作る
        const std::lock_guard<std::mutex> lock(state.m_mutex);
        if (state.m_file.IsOpen()) {
            WriteLineLocked(state, std::move(line));
            return;
        }
        // 開く前（と閉じた後）は、次に開くときまで溜める
        if (state.m_pendingLines.size() < kMaxPendingFileLines) {
            state.m_pendingLines.push_back(std::move(line));
        }
        else {
            ++state.m_droppedPendingLines;
        }
    }
} // namespace Engine
