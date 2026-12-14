#include "Engine/DebugTools/GameViewState.h"

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>

namespace Engine {
    namespace {
        /// @brief 出し方の名前（PlayViewMode の順）。
        constexpr std::array<std::string_view, static_cast<std::size_t>(PlayViewMode::Count)> kPlayViewModeNames = { "Focused", "Maximized", "Unfocused" };
    } // namespace

    std::string_view GetPlayViewModeName(PlayViewMode mode) {
        const auto index = static_cast<std::size_t>(mode);
        return index < kPlayViewModeNames.size() ? kPlayViewModeNames[index] : kPlayViewModeNames[0];
    }

    std::optional<PlayViewMode> FindPlayViewMode(std::string_view name) {
        for (std::size_t i = 0; i < kPlayViewModeNames.size(); ++i) {
            if (kPlayViewModeNames[i] == name) {
                return static_cast<PlayViewMode>(i);
            }
        }
        return std::nullopt;
    }

    GameViewFrame GameViewState::BeginFrame(const PlayFrame& play) {
        const bool wasMaximized = m_isMaximized;
        GameViewFrame frame;
        // 停止（□）: 再生に入ったときに自分で最大表示にした分だけ戻す（手で入った最大表示は残す）。□ と ▷ が同じフレームなら、戻してから入り直す
        if (play.m_shouldRestartScene && m_isMaximizedByPlay) {
            m_isMaximized = false;
            m_isMaximizedByPlay = false;
        }
        // 停止から再生に入った: 選びに従う
        if (play.m_hasEnteredPlay) {
            switch (m_playViewMode) {
            case PlayViewMode::Maximized:
                if (!m_isMaximized) {
                    m_isMaximized = true;
                    m_isMaximizedByPlay = true;
                }
                break;
            case PlayViewMode::Focused:
                // 最大表示の間は、前に出すタブが無い（Game の絵だけが出ている）
                frame.m_shouldFocusGameView = !m_isMaximized;
                break;
            case PlayViewMode::Unfocused:
            case PlayViewMode::Count:
                break;
            }
        }
        // 手の切り替え（帯の印とショートカット）: 入っても戻っても、その後は停止で勝手に戻さない
        if (m_isTogglePending) {
            m_isTogglePending = false;
            m_isMaximized = !m_isMaximized;
            m_isMaximizedByPlay = false;
            if (m_isMaximized) {
                frame.m_shouldFocusGameView = false;
            }
        }
        frame.m_isMaximized = m_isMaximized;
        frame.m_areBarsHidden = m_isMaximized && m_areBarsHiddenWhenMaximized;
        frame.m_hasEnteredMaximized = !wasMaximized && m_isMaximized;
        frame.m_hasLeftMaximized = wasMaximized && !m_isMaximized;
        return frame;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
