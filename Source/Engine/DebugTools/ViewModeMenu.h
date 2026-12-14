#pragma once

#if ENGINE_DEBUG_TOOLS

#include <optional>
#include <span>
#include <string>

#include "Engine/Render/DebugTargetView.h"
#include "Engine/Render/MaterialDebugView.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    class PathTracePass;

    /// @brief Game と Scene の窓の「表示」の一覧の、今の選び（Unity の Scene の窓の Draw Mode に当たる。窓ごとに持つ）。
    /// @note  途中の的（m_debugTargetIndex が 0 以上）を選んでいる間は、材質の表示（m_materialView）を通常に戻す（2 つを重ねない）。途中の的は Game の窓だけ
    ///        （メインの視点の的しか写せない）。描き方のパストレース（m_isPathTraced。PT0）も、材質の表示と途中の的と重ねない（どれかを選ぶと、ほかは通常に戻る。計画の問 T2）。
    struct ViewModeSelection final {
        MaterialDebugView m_materialView = MaterialDebugView::None; ///< 材質と光と色分けの表示（視点の FrameCB の g_materialDebugView）
        int m_debugTargetIndex = -1;                                ///< 窓いっぱいに出す途中の的（RenderSystem::GetDebugTargets の番号。-1 は出さない）
        bool m_isPathTraced = false;                                ///< 描き方がパストレース（参照）か（RenderSystem::SetPathTracedView。PT0）

        [[nodiscard]] bool IsUsual() const { return m_materialView == MaterialDebugView::None && m_debugTargetIndex < 0 && !m_isPathTraced; }
        friend bool operator==(const ViewModeSelection&, const ViewModeSelection&) = default;
    };

    /// @brief 材質と光の表示の名前（言語の字。色分けの枠（DebugColorKey0〜3）は、枠の名前を付けた "色分け: <名前>"）。
    /// @param colorKeys 名前を付けた色分けの枠（RenderSystem::GetDebugColorKeys。名前の無い枠は "色分け <番号>"）
    [[nodiscard]] std::string GetMaterialDebugViewLabel(MaterialDebugView view, std::span<const RenderSystem::DebugColorKeyName> colorKeys, DebugLanguage language);

    /// @brief 今の選びの名前（帯の一覧の字。途中の的は "途中の的: <名前>"、パストレースは "パストレース（参照）"）。
    [[nodiscard]] std::string GetViewModeLabel(const ViewModeSelection& selection, std::span<const RenderSystem::DebugColorKeyName> colorKeys,
        std::span<const DebugTargetEntry> debugTargets, DebugLanguage language);

    /// @brief 帯に「表示」の一覧を出す（見出し: 通常、描き方、材質、光、形、色分け、途中の的）。通常でない間は、一覧の字を黄色にする（通常の絵と取り違えないため）。
    /// @param id                   一覧の ID（窓の中で重ならない ASCII の名前）
    /// @param selection            今の選び
    /// @param colorKeys            名前を付けた色分けの枠（名前の付いた枠だけを出す）
    /// @param debugTargets         途中の的の一覧（空なら「途中の的」の見出しを出さない。Scene の窓）
    /// @param isPathTraceAvailable 「描き方」の見出しと「パストレース（参照）」を出すか（RenderSystem::IsPathTraceAvailable。RayQuery の無い GPU では出さない。PT0）
    /// @return 選び直したフレームだけ、新しい選び
    [[nodiscard]] std::optional<ViewModeSelection> ShowViewModeMenu(const char* id, const ViewModeSelection& selection, std::span<const RenderSystem::DebugColorKeyName> colorKeys,
        std::span<const DebugTargetEntry> debugTargets, bool isPathTraceAvailable, DebugLanguage language);

    /// @brief 帯の「表示」の横に、パストレースの進み（"N / 目標 spp・経過の秒"）と、目標の入力欄と、「やり直す」のボタンを出す（その窓がパストレースのときに呼ぶ。計画の問 T7。PT0）。
    void ShowPathTraceStatus(PathTracePass& pass, DebugLanguage language);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
