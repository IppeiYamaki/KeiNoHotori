#pragma once

#include <cstdint>

/// @brief オプションを開いている間の決まり（Esc でオプションの G01a ②。Engine に触れないので、TestsG01 で試す）。
/// @note  GameMain が 1 つ持ち、SceneFlow が借用で渡す。開く・閉じるは OptionsMenu（RiverScene と TitleScene の Component）が行い、
///        時の倍率（Time::SetTimeScale）は OptionsMenu が、遊びの操作の組（Play と Flow）の切り替えは GameMain が、この状態を見て行う。
///        Time と InputActions は全部の場面で共通なので、場面が下りる時は ForceClose で必ず閉じた形に戻す。
class OptionsPause final {
public:
    /// @brief 開く。
    /// @param frame           今のフレームの番号（Time::GetFrameCount。開いたフレームには閉じない）
    /// @param timeScale       開く前の時の倍率（閉じたら戻す）
    /// @param isMouseCaptured 開く前にマウスを固定していたか（閉じたら、固定していた時だけ固定し直す）
    /// @param canOpen         今開けるか（テントで眠っている間は false）
    /// @return 開いたか（もう開いている、SetBlocked(true) の間、canOpen が false なら false で、何も変えない。戻っている間は開いているので false）
    [[nodiscard]] bool TryOpen(std::uint64_t frame, float timeScale, bool isMouseCaptured, bool canOpen);

    /// @brief 閉じる。
    /// @param frame 今のフレームの番号
    /// @return 閉じたか（開いていない、開いたフレームと同じ、拠点へ戻っている間なら false で、何も変えない）
    [[nodiscard]] bool TryClose(std::uint64_t frame);

    /// @brief 拠点へ戻り始める（開いたまま、時と遊びの操作の組を止めたままにする。「拠点へ戻る」の R2）。
    /// @return 始めたか（開いていないか、もう戻っていれば false で、何も変えない）
    [[nodiscard]] bool BeginReturning();
    /// @brief 拠点へ戻り終えて閉じる（OptionsMenu が、CampReturn が明るくし終えたのを見て呼ぶ。印を下ろすのと閉じるを 1 度に行い、止めを残さない）。
    /// @param frame 今のフレームの番号
    /// @return 閉じたか（戻っていなければ false で、何も変えない。true なら、呼ぶ側は GetSavedTimeScale の倍率とマウスの固定に戻す）
    [[nodiscard]] bool TryFinishReturning(std::uint64_t frame);
    /// @brief 戻っている間の印だけを下ろす（戻る途中で CampReturn が下りる時。閉じるのは ForceClose）。
    void EndReturning() { m_isReturning = false; }
    /// @brief 拠点へ戻っている間か（暗くしてから明るくなるまで。開く・閉じる・タイトルへの頼みを受けない）。
    [[nodiscard]] bool IsReturning() const { return m_isReturning; }

    /// @brief 場面が下りる時に、開いていれば閉じた形にする（フレームを見ない。タイトルへの頼みと、戻っている間の印も消す）。
    /// @return 開いていたか（true なら、呼ぶ側は GetSavedTimeScale の倍率に戻す）
    [[nodiscard]] bool ForceClose();

    /// @brief 開けなくする・開けるように戻す（場面の切り替えを始めた後は true。RiverScene の OnLoad で false に戻す）。
    void SetBlocked(bool isBlocked) { m_isBlocked = isBlocked; }

    [[nodiscard]] bool IsOpen() const { return m_isOpen; }
    [[nodiscard]] bool IsBlocked() const { return m_isBlocked; }
    /// @brief 最後に開いた時の、開く前の時の倍率。
    [[nodiscard]] float GetSavedTimeScale() const { return m_savedTimeScale; }
    /// @brief 最後に開いた時に、マウスを固定していたか。
    [[nodiscard]] bool WasMouseCaptured() const { return m_wasMouseCaptured; }
    /// @brief 遊びの操作の組（Play と Flow）を有効にしておくか（GameMain が毎フレーム見る。開いている間は false）。
    [[nodiscard]] bool ShouldEnablePlayInput() const { return !m_isOpen; }

    /// @brief そのフレームに開いたか（開いたクリックで、開いた画面のボタンを押さない。G01a ③）。
    [[nodiscard]] bool IsOpenedAt(std::uint64_t frame) const { return m_isOpen && m_openedFrame == frame; }
    /// @brief 開いているか、そのフレームに閉じたか（閉じたクリックで、下の画面のボタンを押さない。G01a ③）。
    [[nodiscard]] bool IsOpenOrClosedAt(std::uint64_t frame) const { return m_isOpen || (m_hasClosed && m_closedFrame == frame); }

    /// @brief 「ゲームを終わる」を頼む（GameMain が次の OnUpdate で受けて Application::RequestQuit を呼ぶ。G01a ③）。
    void RequestQuit() { m_isQuitRequested = true; }
    /// @brief 終わる頼みを受け取る（あれば true を返して消す）。
    [[nodiscard]] bool ConsumeQuitRequest();
    /// @brief 「タイトルへ」を頼む（RiverScene が受けて、Backspace と同じ道で切り替える。G01a ③。拠点へ戻っている間は受けない）。
    void RequestBackToTitle() { m_isBackToTitleRequested = !m_isReturning; }
    /// @brief タイトルへの頼みを受け取る（あれば true を返して消す）。
    [[nodiscard]] bool ConsumeBackToTitleRequest();

private:
    bool m_isOpen = false;
    bool m_isBlocked = false;
    bool m_wasMouseCaptured = false;
    bool m_hasClosed = false;              ///< TryClose で 1 回でも閉じたか
    bool m_isQuitRequested = false;        ///< 「ゲームを終わる」を押したか
    bool m_isBackToTitleRequested = false; ///< 「タイトルへ」を押したか
    bool m_isReturning = false;            ///< 拠点へ戻っている間か（「拠点へ戻る」の R2）
    float m_savedTimeScale = 1.0f;
    std::uint64_t m_openedFrame = 0;
    std::uint64_t m_closedFrame = 0; ///< 最後に TryClose で閉じたフレーム
};
