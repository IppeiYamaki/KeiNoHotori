#pragma once

#include <vector>

namespace Engine {
    /// @brief 段の作り方（DOD-2 の ⑥。AssetManager.h が読むので、D3D12 のヘッダーに触れる物を include しない）。
    struct MeshLodBuildSettings final {
        /// 段 1 から順の、元の三角形に対する割合（1〜7 個。0 より大きく 1 より小さく、狭義の減少）
        std::vector<float> m_ratios{ 0.5f, 0.25f, 0.1f };
    };
} // namespace Engine
