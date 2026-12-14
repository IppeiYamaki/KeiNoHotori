#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <optional>
#include <string_view>

#include "Engine/DebugTools/PlayModeState.h"

namespace Engine {
    /// @brief 停止から再生に入ったときの、Debug の Game の窓の出し方（Game の窓の帯の「再生のとき」の選び）。
    enum class PlayViewMode : std::uint8_t {
        Focused,   ///< Game の窓のタブを前に出す（既定。8c-2b からの動き）
        Maximized, ///< Game の絵を最大表示にし、停止（□）で元の配置に戻す
        Unfocused, ///< 何もしない（今、前に出ている窓のまま再生する）
        Count,
    };

    /// @brief 出し方の名前（imgui.ini の自前の節に書く英語。"Focused" / "Maximized" / "Unfocused"。コードの識別子と同じなので訳さない）。
    [[nodiscard]] std::string_view GetPlayViewModeName(PlayViewMode mode);

    /// @brief 名前から出し方を引く。
    /// @return 知らない名前なら std::nullopt（大文字と小文字は区別する）
    [[nodiscard]] std::optional<PlayViewMode> FindPlayViewMode(std::string_view name);

    /// @brief そのフレームの頭に決まった、Game の窓の形（GameViewState::BeginFrame が返す）。
    struct GameViewFrame final {
        bool m_isMaximized = false;         ///< 最大表示か（Game の絵を、ほかの窓を出さずに窓の全体に出す）
        bool m_areBarsHidden = false;       ///< 最大表示の間、一番上の帯と Game の窓の帯も出さないか（最大表示でなければ false）
        bool m_shouldFocusGameView = false; ///< Game の窓のタブを前に出すフレームか（「前に出す」の選びで、最大表示でないときに再生に入ったフレーム）
        bool m_hasEnteredMaximized = false; ///< このフレームに最大表示に入ったか
        bool m_hasLeftMaximized = false;    ///< このフレームに最大表示から戻ったか
    };

    /// @brief Debug の Game の窓の最大表示の状態。再生に入った・停止したフレーム（PlayFrame）と、手の切り替えの頼みから、そのフレームの形を決める。
    /// @note  D3D12 も ImGui も Scene も知らない値の部品（PlayModeState と同じ形。Tests12 の組 game-view が確かめる）。決まり:
    ///        - 選びが Maximized のとき、停止から再生に入ったフレーム（PlayFrame::m_hasEnteredPlay）に最大表示にし、停止（m_shouldRestartScene）で戻す。
    ///          一時停止の間は、最大表示のまま。起動のときの再生（PlayModeState の初めの状態が Playing）は「再生に入った」に数えないので、最大表示にしない。
    ///        - 停止で戻すのは、再生に入ったときに自分で最大表示にした分だけ。手の切り替え（RequestToggleMaximized。帯の印とショートカット）で入った
    ///          最大表示は、停止しても残る。再生の間に手で戻したら、停止では何も変えない（次に再生に入ると、また最大表示にする）。
    ///        - 選びを再生の間に変えても、今の形は変えない（次に再生に入ったときから効く）。
    ///        - 手の切り替えの頼みは、次の BeginFrame で 1 回だけ効く（同じフレームに何度頼んでも 1 回）。
    class GameViewState final {
    public:
        /// @brief 再生に入ったときの出し方（既定 Focused）。
        void SetPlayViewMode(PlayViewMode mode) { m_playViewMode = mode; }
        [[nodiscard]] PlayViewMode GetPlayViewMode() const { return m_playViewMode; }

        /// @brief 最大表示の間、一番上の帯と Game の窓の帯も出さないか（既定 false。最大表示でない間は効かない）。
        void SetBarsHiddenWhenMaximized(bool isHidden) { m_areBarsHiddenWhenMaximized = isHidden; }
        [[nodiscard]] bool AreBarsHiddenWhenMaximized() const { return m_areBarsHiddenWhenMaximized; }

        /// @brief 最大表示を手で切り替える頼み（次の BeginFrame で効く。再生・停止・一時停止のどれでも）。
        void RequestToggleMaximized() { m_isTogglePending = true; }

        /// @brief フレームの頭に 1 回呼び（PlayModeState::BeginFrame の後）、そのフレームの形を返す（頼みの印を消す）。
        /// @param play そのフレームの再生の移り変わり（PlayModeState::BeginFrame が返した物）
        [[nodiscard]] GameViewFrame BeginFrame(const PlayFrame& play);

        /// @brief 今、最大表示か（最後の BeginFrame で決まった形）。
        [[nodiscard]] bool IsMaximized() const { return m_isMaximized; }

        /// @brief 今、帯も隠しているか（最大表示で、帯も隠す印が on）。
        [[nodiscard]] bool AreBarsHidden() const { return m_isMaximized && m_areBarsHiddenWhenMaximized; }

    private:
        PlayViewMode m_playViewMode = PlayViewMode::Focused;
        bool m_isMaximized = false;
        bool m_isMaximizedByPlay = false;          ///< 再生に入ったときに自分で最大表示にしたか（停止で戻すのは、この分だけ）
        bool m_areBarsHiddenWhenMaximized = false; ///< 最大表示の間、帯も隠すか
        bool m_isTogglePending = false;            ///< 前の BeginFrame の後に、手の切り替えを頼まれたか
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
