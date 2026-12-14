#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

/// @brief オプションのボタンが行う事（G01a ③）。
enum class OptionsCommand {
    Continue,    ///< 続ける（閉じる）
    KeyBindings, ///< キーの割り当て（③ では押せない。④ で画面を足す）
    ReturnToCamp, ///< 拠点へ戻る（川辺だけ。確認の画面を開く。「拠点へ戻る」の R2）
    BackToTitle, ///< タイトルへ（川辺だけ）
    Quit,        ///< ゲームを終わる
};

/// @brief オプションを閉じている時に Options か MenuBack（どちらも既定は Esc）を押した時に行う事（G01a ③）。
enum class EscapeAction {
    None,         ///< 何もしない
    CloseOverlay, ///< 開いている画面（手帳）を閉じるだけ
    OpenOptions,  ///< オプションを開く
};

/// @brief オプションのボタン 1 つ。
struct MenuButtonSpec {
    OptionsCommand m_command = OptionsCommand::Continue;
    const wchar_t* m_label = L"";
    bool m_isEnabled = true;
    bool m_hasReasonLine = false; ///< 下に理由の 1 行の場所を取るか（拠点へ戻る。押せない時に訳を出す。字が空でも場所は取る）
};

/// @brief 「拠点へ戻る」の確認の画面で、このフレームに行う事（「拠点へ戻る」の R2）。
enum class ConfirmChoice {
    None,   ///< 何もしない
    Cancel, ///< 何も変えずにオプションへ戻る（やめる・MenuBack・Options）
    Accept, ///< 戻る
};

/// @brief 確認の画面のボタン（上にいる物）。
enum class ConfirmButton {
    None,
    Cancel, ///< やめる
    Accept, ///< 戻る
};

/// @brief オプションのボタンの並びと、押した時に選ぶ物（G01a ③。Engine に触れないので、TestsG01 で試す）。
/// @note  画面の物（UiImage と UiText）は OptionsMenu が作り、当たり（UiImage::IsScreenPointInside）も OptionsMenu が見る。ここは並びと選び方だけ。
namespace MenuButtons {
    /// @brief ボタンの大きさと間（基準の解像度 1280 × 720 の画素）。
    inline constexpr float kButtonWidth = 320.0f;
    inline constexpr float kButtonHeight = 48.0f;
    inline constexpr float kButtonSpacing = 60.0f;
    /// @brief 理由の 1 行に取る高さ（m_hasReasonLine のボタンの下に足す）。
    inline constexpr float kReasonLineHeight = 26.0f;

    /// @brief オプションのボタンを上から並べる。
    /// @param isTitle     タイトルで開いたか（タイトルでは「タイトルへ」を出さない）
    /// @param canEditKeys キーの割り当ての画面を開けるか（利用者のフォルダが使えない時は false で、「キーの割り当て」を灰色にする。G01a ④）
    /// @param canReturnToCamp 今拠点へ戻れるか（false なら「拠点へ戻る」を灰色にする。タイトルでは出さないので見ない。「拠点へ戻る」の R2）
    [[nodiscard]] std::vector<MenuButtonSpec> BuildOptions(bool isTitle, bool canEditKeys, bool canReturnToCamp);

    /// @brief ボタンの真ん中の y を上から並べる（理由の 1 行の場所を、そのボタンの下に足す。並びの真ん中を 0 にし、上が正）。
    [[nodiscard]] std::vector<float> ComputeCentersY(std::span<const MenuButtonSpec> buttons);

    /// @brief ボタンの並びの高さ（ボタンごとの間と、理由の 1 行の場所の合計）。
    [[nodiscard]] float ComputeListHeight(std::span<const MenuButtonSpec> buttons);

    /// @brief 確認の画面で、このフレームに行う事を選ぶ（開いたフレームは何もしない。Esc の 2 つはやめる。クリックは上にいるボタンだけ）。
    /// @param isOpenedFrame    開いたフレームか
    /// @param isOptionsPressed Options を押したか
    /// @param isBackPressed    MenuBack を押したか
    /// @param isClickPressed   MenuClick を押したか
    /// @param hovered          マウスが上にいるボタン
    [[nodiscard]] ConfirmChoice DecideConfirm(bool isOpenedFrame, bool isOptionsPressed, bool isBackPressed, bool isClickPressed, ConfirmButton hovered);

    /// @brief index 番目（上から 0）のボタンの真ん中の y（並びの真ん中を 0 にし、上が正。基準の解像度の画素）。
    [[nodiscard]] float ComputeCenterY(std::size_t index, std::size_t count);

    /// @brief 押した時に行う事を選ぶ（上にいるボタンが無いか、押せないボタンなら選ばない）。
    /// @param buttons 並び
    /// @param hovered 上にいるボタンの番号（無ければ nullopt）
    [[nodiscard]] std::optional<OptionsCommand> Choose(std::span<const MenuButtonSpec> buttons, std::optional<std::size_t> hovered);

    /// @brief オプションを閉じている時の Esc の行い（手帳を開いていれば、手帳を閉じるだけでオプションは開かない。何も開いていない時の MenuBack は何もしない）。
    /// @param isOptionsPressed Options を押したか
    /// @param isBackPressed    MenuBack を押したか
    /// @param isOverlayOpen    手帳を開いているか
    [[nodiscard]] EscapeAction DecideEscape(bool isOptionsPressed, bool isBackPressed, bool isOverlayOpen);
} // namespace MenuButtons
