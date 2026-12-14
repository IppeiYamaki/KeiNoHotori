#include "Engine/DebugTools/EditorGrid.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace Engine {
    namespace {
        /// @brief 格子の線の段（入れる順。後の段ほど、交わる所で上に出る）。
        enum class GridLineRank : std::uint8_t {
            Minor, ///< 1 m おき
            Major, ///< ワールドの値が 10 の倍数
            Axis,  ///< 軸（ワールドの値が 0）
        };

        /// @brief 注視点の成分 1 つから、格子の中心の値（m。明るい線の間隔の倍数）を出す（有限でなければ 0。範囲の外は端で止めてから丸める）。
        [[nodiscard]] std::int64_t SnapGridCenter(float value) {
            const float finiteValue = std::isfinite(value) ? value : 0.0f;
            const float clampedValue = std::clamp(finiteValue, -EditorGridStyle::kMaxCenter, EditorGridStyle::kMaxCenter);
            return static_cast<std::int64_t>(std::llround(clampedValue / static_cast<float>(EditorGridStyle::kMajorInterval))) * EditorGridStyle::kMajorInterval;
        }

        /// @brief ワールドの値 coordinate（m）の線の段。
        [[nodiscard]] GridLineRank GetGridLineRank(std::int64_t coordinate) {
            if (coordinate == 0) {
                return GridLineRank::Axis;
            }
            return coordinate % EditorGridStyle::kMajorInterval == 0 ? GridLineRank::Major : GridLineRank::Minor;
        }

        /// @brief 段の色（軸の色は、線の向きで違うので引数で受ける）。
        [[nodiscard]] Vector4 GetGridLineColor(GridLineRank rank, const Vector4& axisColor) {
            switch (rank) {
            case GridLineRank::Axis:
                return axisColor;
            case GridLineRank::Major:
                return EditorGridStyle::kMajorColor;
            default:
                return EditorGridStyle::kMinorColor;
            }
        }
    } // namespace

    void BuildEditorGridLines(const Vector3& focus, std::vector<DebugLine>& lines) {
        lines.clear();
        lines.reserve(EditorGridStyle::kLineCount);
        const std::int64_t centerX = SnapGridCenter(focus.x);
        const std::int64_t centerZ = SnapGridCenter(focus.z);
        const float minX = static_cast<float>(centerX - EditorGridStyle::kHalfLineCount);
        const float maxX = static_cast<float>(centerX + EditorGridStyle::kHalfLineCount);
        const float minZ = static_cast<float>(centerZ - EditorGridStyle::kHalfLineCount);
        const float maxZ = static_cast<float>(centerZ + EditorGridStyle::kHalfLineCount);
        // 暗い灰 → 明るい灰 → 軸の線の順に入れる（交わる所で、後に入れた明るい線が上に出る）
        constexpr std::array<GridLineRank, 3> kRanks = { GridLineRank::Minor, GridLineRank::Major, GridLineRank::Axis };
        for (const GridLineRank rank : kRanks) {
            for (int offset = -EditorGridStyle::kHalfLineCount; offset <= EditorGridStyle::kHalfLineCount; ++offset) {
                // z が一定で x に沿う線（z = 0 の線は x 軸）
                const std::int64_t z = centerZ + offset;
                if (GetGridLineRank(z) == rank) {
                    const float lineZ = static_cast<float>(z);
                    lines.push_back(DebugLine{ Vector3(minX, 0.0f, lineZ), Vector3(maxX, 0.0f, lineZ), GetGridLineColor(rank, EditorGridStyle::kXAxisColor) });
                }
                // x が一定で z に沿う線（x = 0 の線は z 軸）
                const std::int64_t x = centerX + offset;
                if (GetGridLineRank(x) == rank) {
                    const float lineX = static_cast<float>(x);
                    lines.push_back(DebugLine{ Vector3(lineX, 0.0f, minZ), Vector3(lineX, 0.0f, maxZ), GetGridLineColor(rank, EditorGridStyle::kZAxisColor) });
                }
            }
        }
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
