#pragma once

#include <optional>
#include <string_view>

#include "Engine/Platform/InputActions.h"
#include "Engine/Utility/Assert.h"

/// @brief Game の操作の名前（GameMain::OnInitialize が InputActions に登録し、Scene と Component は OnLoad / OnStart で FindAction で引く。FW12 の 8a の見本の形）。
/// @note  名前はここにだけ書く（登録する所と引く所で同じ定数を使い、文字の食い違いを無くす）。キーとパッドの割り当ては GameInput::RegisterActions に
///        だけ書き、Game のほかのコードはキーとボタンを直に見ない（FW12-INP-001）。川辺の中の操作は組 Play。
namespace GameActions {
    inline constexpr std::string_view kSystemMap = "System"; ///< 組: ゲームの外の操作（オプション、撮る、全画面、シェーダーの読み直し）
    inline constexpr std::string_view kFlowMap = "Flow";     ///< 組: 場面の流れ（TitleScene → LoadingScene → RiverScene → TitleScene）の操作
    inline constexpr std::string_view kMenuMap = "Menu";     ///< 組: オプションなどの画面の操作（いつも有効。替えない。G01a ②）

    inline constexpr std::string_view kPlayMap = "Play"; ///< 組: 川辺の中の操作（歩く、見る、座る）

    inline constexpr std::string_view kMove = "Move";           ///< 歩く（WASD、左スティック。Axis2D）
    inline constexpr std::string_view kLook = "Look";           ///< 見回す（マウスの動き。Axis2D。1 フレームの画素）
    inline constexpr std::string_view kLookStick = "LookStick"; ///< 見回す（右スティック。Axis2D。-1〜1）
    inline constexpr std::string_view kSit = "Sit";             ///< 座る・立つ（C、パッドの B）
    inline constexpr std::string_view kJump = "Jump";           ///< 跳ぶ（Space、パッドの A。立っている間だけ。椅子に座っている間の Space は FastForward）
    inline constexpr std::string_view kRun = "Run";             ///< 走る（Shift、パッドの左スティックの押し込み。押している間、歩きの 2 倍の速さ）
    inline constexpr std::string_view kCast = "Cast";           ///< 押して溜め、離して投げる（左ボタン。マウスを固定している間）
    inline constexpr std::string_view kRetrieve = "Retrieve";   ///< 糸を上げる（右ボタン）
    inline constexpr std::string_view kInteract = "Interact";   ///< 調べる（E、パッドの Y。テントで眠る d4、椅子に座る d7）
    inline constexpr std::string_view kFastForward = "FastForward"; ///< 椅子に座っている間、押している間だけ時を早く進める（Space、パッドの RB。d7）
    inline constexpr std::string_view kJournal = "Journal";     ///< 釣りの手帳を開く・閉じる（J。l2）
    inline constexpr std::string_view kItemRing = "ItemRing";   ///< 持ち物のリング（Tab、パッドの LB。押している間だけ出す。d3r）
    inline constexpr std::string_view kCaptureMouse = "CaptureMouse"; ///< 窓をクリックして、マウスを視点に使い始める（左ボタン）
    inline constexpr std::string_view kReleaseMouse = "ReleaseMouse"; ///< マウスを視点から離す（Alt）
    inline constexpr std::string_view kOptions = "Options";                       ///< オプションを開く・閉じる（Esc。替えてよい。G01a ②。今まで Esc で終わっていた Quit の代わり）
    inline constexpr std::string_view kMenuBack = "MenuBack";                     ///< 開いている画面を 1 つ戻る（Esc。替えない。何も開いていない時は何もしない）
    inline constexpr std::string_view kMenuClick = "MenuClick";                   ///< 画面の部品を押す（左ボタン。替えない。キーの割り当てが壊れてもマウスで終われるように）
    inline constexpr std::string_view kMenuRemove = "MenuRemove";                 ///< キーの割り当ての画面で、札の割り当てを消す（右ボタン。替えない。G01a ④）
    inline constexpr std::string_view kScreenshot = "Screenshot";                 ///< 画面を PNG に撮る（F9、パッドの Start）
    inline constexpr std::string_view kToggleFullscreen = "ToggleFullscreen";     ///< 全画面（枠なしの最大化）にするか戻す（F11。Debug と Release。Alt+Enter は Engine（Window）が受ける）
    inline constexpr std::string_view kReloadShaders = "ReloadShaders";           ///< Engine の標準のシェーダーと Game のシェーダーを元の .hlsl から読み直す（F5。Debug だけ）
    inline constexpr std::string_view kStartGame = "StartGame";                   ///< TitleScene から LoadingScene へ（Enter、パッドの X。左クリックは「始める」のボタンを MenuClick で押す。G01a ③）
    inline constexpr std::string_view kBackToTitle = "BackToTitle";               ///< RiverScene と LoadingScene から TitleScene へ（Backspace、パッドの Back）

    /// @brief 名前から操作の持ち手を引く（Scene の OnLoad と Component の OnStart で 1 回。毎フレーム引かない）。
    /// @param actions 引く InputActions
    /// @param name    操作の名前（この名前空間の定数）
    /// @return 持ち手。GameInput::RegisterActions で登録していない名前なら、アサートで知らせて無効の持ち手（読むと InputActions がアサートで知らせ、false か 0）
    [[nodiscard]] inline Engine::InputActionId Find(const Engine::InputActions& actions, std::string_view name) {
        const std::optional<Engine::InputActionId> action = actions.FindAction(name);
        ENGINE_ASSERT(action.has_value(), "An input action is not registered (GameInput::RegisterActions).");
        return action.value_or(Engine::InputActionId{});
    }
} // namespace GameActions
