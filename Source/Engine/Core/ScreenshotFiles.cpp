#include "Engine/Core/ScreenshotFiles.h"

#include <chrono>
#include <format>
#include <system_error>

#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        constexpr int kMaxSuffix = 99; ///< TryMakeUnusedPath が付ける番号の上限（_2 から _99 まで）

        /// @brief path にファイルかフォルダがあるか（調べられなかったときも「ある」として、その名前を使わない）。
        [[nodiscard]] bool IsTaken(const std::filesystem::path& path) {
            std::error_code error;
            const bool exists = std::filesystem::exists(path, error);
            return exists || error;
        }
    } // namespace

    std::string MakeScreenshotFileName(const std::tm& localTime, int milliseconds) {
        ENGINE_ASSERT(milliseconds >= 0 && milliseconds <= 999, "Milliseconds of a screenshot file name must be 0 to 999.");
        return std::format("Screenshot_{:04}{:02}{:02}_{:02}{:02}{:02}_{:03}.png", localTime.tm_year + 1900, localTime.tm_mon + 1, localTime.tm_mday, localTime.tm_hour,
            localTime.tm_min, localTime.tm_sec, milliseconds);
    }

    std::string MakeScreenshotFileNameNow() {
        // current_zone は ICU に頼るので使わず、system_clock の秒を localtime_s でローカル時刻にする
        const std::chrono::system_clock::time_point now = std::chrono::system_clock::now();
        const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
        std::tm localTime{};
        localtime_s(&localTime, &seconds);
        const auto sinceEpoch = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        return MakeScreenshotFileName(localTime, static_cast<int>(sinceEpoch % 1000));
    }

    std::optional<std::filesystem::path> TryMakeUnusedPath(const std::filesystem::path& path) {
        if (!IsTaken(path)) {
            return path;
        }
        const std::filesystem::path stem = path.stem();
        const std::filesystem::path extension = path.extension();
        for (int suffix = 2; suffix <= kMaxSuffix; ++suffix) {
            std::filesystem::path candidate = path.parent_path() / stem;
            candidate += std::format(L"_{}", suffix);
            candidate += extension;
            if (!IsTaken(candidate)) {
                return candidate;
            }
        }
        return std::nullopt;
    }
} // namespace Engine
