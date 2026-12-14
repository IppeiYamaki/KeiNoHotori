#pragma once

#if ENGINE_DEBUG_TOOLS

#include <string_view>

namespace Engine {
    /// @brief このビルドの FW12 のコミット（短い形。ビルドのときに Directory.Build.targets が埋める。git が無いか埋めていない写しは "unknown"）。
    ///        エディターの「この版について」が出す（エンジン化の E0b）。
    [[nodiscard]] std::string_view GetBuildCommit();

    /// @brief このビルドの構成の名前（"Debug"、"Development"。埋めていない写しは "unknown"）。
    [[nodiscard]] std::string_view GetBuildConfiguration();
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
