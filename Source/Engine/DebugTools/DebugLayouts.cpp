#if ENGINE_DEBUG_TOOLS

#include "Engine/DebugTools/DebugLayouts.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace Engine {
    namespace {
        constexpr std::string_view kFourColumnsKey = "FourColumns"; ///< 4 列の配置の名前（imgui.ini）
        constexpr std::string_view kClassicKey = "Classic";         ///< 従来の配置の名前（imgui.ini）
        constexpr std::string_view kTallKey = "Tall";               ///< 縦長の配置の名前（imgui.ini）
        constexpr std::string_view kWideKey = "Wide";               ///< 横長の配置の名前（imgui.ini）
        constexpr std::string_view kFormerDefaultKey = "Default";   ///< 従来の配置の前の名前（2026-11-25 より前の imgui.ini。Classic として読む）
    } // namespace

    DebugLayoutSlot GetDebugLayoutSlot(DebugLayout layout, DebugDockArea area) {
        switch (layout) {
        case DebugLayout::FourColumns:
            switch (area) {
            case DebugDockArea::Left: return DebugLayoutSlot::Hierarchy;
            case DebugDockArea::SceneView:
            case DebugDockArea::SceneTools: return DebugLayoutSlot::ViewTop;
            case DebugDockArea::Center: return DebugLayoutSlot::ViewBottom;
            case DebugDockArea::RightTop: return DebugLayoutSlot::Inspector;
            case DebugDockArea::Project: return DebugLayoutSlot::ToolTop;
            case DebugDockArea::RightBottom:
            case DebugDockArea::Bottom: return DebugLayoutSlot::ToolBottom;
            }
            return DebugLayoutSlot::ToolBottom;
        case DebugLayout::Tall:
        case DebugLayout::Wide:
            switch (area) {
            case DebugDockArea::Left: return DebugLayoutSlot::Hierarchy;
            case DebugDockArea::Center:
            case DebugDockArea::SceneView:
            case DebugDockArea::SceneTools: return DebugLayoutSlot::ViewTop;
            case DebugDockArea::RightTop: return DebugLayoutSlot::Inspector;
            case DebugDockArea::Project:
            case DebugDockArea::RightBottom:
            case DebugDockArea::Bottom: return DebugLayoutSlot::ToolBottom;
            }
            return DebugLayoutSlot::ToolBottom;
        case DebugLayout::Classic:
            break;
        }
        // 従来: Scene の窓は Game の窓の右のタブ、プロジェクトの窓と途中の的はログの右のタブ（9l の前と同じ場所）
        switch (area) {
        case DebugDockArea::Left: return DebugLayoutSlot::Left;
        case DebugDockArea::Center:
        case DebugDockArea::SceneView: return DebugLayoutSlot::Center;
        case DebugDockArea::RightTop: return DebugLayoutSlot::RightTop;
        case DebugDockArea::RightBottom: return DebugLayoutSlot::RightBottom;
        case DebugDockArea::Bottom:
        case DebugDockArea::Project:
        case DebugDockArea::SceneTools: return DebugLayoutSlot::Bottom;
        }
        return DebugLayoutSlot::Center;
    }

    std::string_view GetDebugLayoutKey(DebugLayout layout) {
        switch (layout) {
        case DebugLayout::FourColumns: return kFourColumnsKey;
        case DebugLayout::Classic: return kClassicKey;
        case DebugLayout::Tall: return kTallKey;
        case DebugLayout::Wide: return kWideKey;
        }
        return kFourColumnsKey;
    }

    std::optional<DebugLayout> FindDebugLayoutByKey(std::string_view key) {
        for (const DebugLayout layout : { DebugLayout::FourColumns, DebugLayout::Classic, DebugLayout::Tall, DebugLayout::Wide }) {
            if (key == GetDebugLayoutKey(layout)) {
                return layout;
            }
        }
        if (key == kFormerDefaultKey) {
            return DebugLayout::Classic;
        }
        return std::nullopt;
    }

    DebugViewColumnSize SolveDebugViewColumn(float columnHeight, DebugViewChrome top, DebugViewChrome bottom, float aspect, float minWidth, float maxWidth,
        float minHeight) {
        DebugViewColumnSize result;
        const bool isFinite = std::isfinite(columnHeight) && std::isfinite(top.m_width) && std::isfinite(top.m_height) && std::isfinite(bottom.m_width) &&
                              std::isfinite(bottom.m_height) && std::isfinite(aspect) && std::isfinite(minWidth) && std::isfinite(maxWidth) && std::isfinite(minHeight);
        if (!isFinite || aspect <= 0.0f || columnHeight < 2.0f * minHeight || maxWidth < minWidth) {
            result.m_width = isFinite ? std::max(minWidth, maxWidth) : 0.0f;
            result.m_topHeight = isFinite ? columnHeight * 0.5f : 0.0f;
            return result;
        }
        // 上: W − top.w = aspect × (h − top.h)、下: W − bottom.w = aspect × (H − h − bottom.h)。引くと、h が 1 つの式で出る
        const float solvedTop = ((bottom.m_width - top.m_width) / aspect + columnHeight + top.m_height - bottom.m_height) * 0.5f;
        const float topHeight = std::clamp(solvedTop, minHeight, columnHeight - minHeight);
        bool isAspectKept = topHeight == solvedTop;
        // 上と下の絵の場所が縦横比どおりになる幅（止めていなければ同じ値）。止めたときは小さい方（もう一方の絵は、縦が余る）
        const float topWidth = top.m_width + aspect * (topHeight - top.m_height);
        const float bottomWidth = bottom.m_width + aspect * (columnHeight - topHeight - bottom.m_height);
        const float solvedWidth = std::min(topWidth, bottomWidth);
        const float width = std::clamp(solvedWidth, minWidth, maxWidth);
        isAspectKept = isAspectKept && width == solvedWidth;
        result.m_width = width;
        result.m_topHeight = topHeight;
        result.m_isAspectKept = isAspectKept;
        return result;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
