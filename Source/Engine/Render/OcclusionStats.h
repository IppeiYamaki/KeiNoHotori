#pragma once

#include <cstdint>

namespace Engine {
    /// @brief 遮蔽のカリング（DOD-2 の ⑧'）のメインの視点の数（GPU の数え札を数フレーム遅れで読み戻した物。Debug でも Release でも読む）。
    struct OcclusionStats final {
        std::uint32_t m_candidateCount = 0; ///< 載せた候補（視錐台で見える物）
        std::uint32_t m_phase1Count = 0;    ///< 1 段目で描いた数
        std::uint32_t m_phase2Count = 0;    ///< 2 段目で描いた数
        std::uint32_t m_occludedCount = 0;  ///< 遮蔽で外した数
    };
} // namespace Engine
