#include "Engine/DebugTools/BuildInfo.h"

#if ENGINE_DEBUG_TOOLS

// ビルドのときに中間のフォルダへ書くヘッダー（Directory.Build.targets の WriteFrameworkBuildInfo）。無い写し（LT12 の Tests12 など）は "unknown" にする
#if __has_include("FrameworkBuildInfo.generated.h")
#include "FrameworkBuildInfo.generated.h"
#define ENGINE_HAS_BUILD_INFO 1
#else
#define ENGINE_HAS_BUILD_INFO 0
#endif

namespace Engine {
    std::string_view GetBuildCommit() {
#if ENGINE_HAS_BUILD_INFO
        return kFrameworkBuildCommit;
#else
        return "unknown";
#endif
    }

    std::string_view GetBuildConfiguration() {
#if ENGINE_HAS_BUILD_INFO
        return kFrameworkBuildConfiguration;
#else
        return "unknown";
#endif
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
