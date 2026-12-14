#include "Game/GameInput.h"

#include <array>
#include <string>

#include "Engine/Platform/Input.h"
#include "Game/GameActions.h"

namespace {
    using Part = Engine::InputAxisPart;

    /// @brief キーの割り当ての画面の行（RegisterActions の割り当てと同じ向き。替えてよい操作を足したら、ここにも足す。1 頁 9 行まで）。
    constexpr std::array<KeyBindingRow, 18> kRows = { {
        { 0, GameActions::kMove, Part::PositiveY, L"前へ" },
        { 0, GameActions::kMove, Part::NegativeY, L"後ろへ" },
        { 0, GameActions::kMove, Part::NegativeX, L"左へ" },
        { 0, GameActions::kMove, Part::PositiveX, L"右へ" },
        { 0, GameActions::kRun, Part::Whole, L"走る" },
        { 0, GameActions::kJump, Part::Whole, L"跳ぶ" },
        { 0, GameActions::kSit, Part::Whole, L"座る・立つ" },
        { 0, GameActions::kInteract, Part::Whole, L"調べる" },
        { 1, GameActions::kCast, Part::Whole, L"投げる（押して溜める）" },
        { 1, GameActions::kRetrieve, Part::Whole, L"糸を上げる" },
        { 1, GameActions::kFastForward, Part::Whole, L"早送り（座っている時）" },
        { 1, GameActions::kJournal, Part::Whole, L"手帳" },
        { 1, GameActions::kItemRing, Part::Whole, L"持ち物（押している間）" },
        { 2, GameActions::kStartGame, Part::Whole, L"始める（タイトル）" },
        { 2, GameActions::kBackToTitle, Part::Whole, L"タイトルへ戻る" },
        { 2, GameActions::kScreenshot, Part::Whole, L"画面を撮る" },
        { 2, GameActions::kToggleFullscreen, Part::Whole, L"全画面" },
        { 2, GameActions::kOptions, Part::Whole, L"オプション" },
    } };

    constexpr std::array<const wchar_t*, 3> kPageLabels = { L"動き", L"釣りと持ち物", L"そのほか" };
} // namespace

namespace GameInput {
    GameInputHandles RegisterActions(Engine::InputActions& actions) {
        GameInputHandles handles;
        // 名前は GameActions.h の定数、割り当てはここにだけ書く（FW12-INP-001）。Scene と Component は FindAction で名前から持ち手を引く
        const Engine::InputActionMapId system = actions.AddMap(GameActions::kSystemMap);
        const Engine::InputActionMapId flow = actions.AddMap(GameActions::kFlowMap);
        handles.m_flowMap = flow;

        // System: ゲームの外の操作（GameMain と OptionsMenu が読む）
        // Options（Esc）: オプションを開く・閉じる（G01a ②。今まで Esc で終わっていた Quit の代わり。終わるのは、オプションの「ゲームを終わる」と × と Alt+F4。③）
        actions.AddBinding(actions.AddAction(system, GameActions::kOptions, Engine::InputActionKind::Button), Engine::InputBinding::FromKey(Engine::Key::Escape));
        // Screenshot: F12 は、デバッガーを付けていると止められるキーで、PrintScreen は WM_KEYDOWN が来ないので使わない
        handles.m_screenshotAction = actions.AddAction(system, GameActions::kScreenshot, Engine::InputActionKind::Button);
        actions.AddBinding(handles.m_screenshotAction, Engine::InputBinding::FromKey(Engine::Key::F9));
        actions.AddBinding(handles.m_screenshotAction, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::Start));
        // ToggleFullscreen（F11。8d）: 全画面にするか戻す。Alt+Enter は Engine（Window）が受けるので、ここには割り当てない（Enter を使う StartGame と重ならない）
        handles.m_toggleFullscreenAction = actions.AddAction(system, GameActions::kToggleFullscreen, Engine::InputActionKind::Button);
        actions.AddBinding(handles.m_toggleFullscreenAction, Engine::InputBinding::FromKey(Engine::Key::F11));
#if ENGINE_DEBUG_TOOLS
        handles.m_reloadShadersAction = actions.AddAction(system, GameActions::kReloadShaders, Engine::InputActionKind::Button);
        actions.AddBinding(handles.m_reloadShadersAction, Engine::InputBinding::FromKey(Engine::Key::F5));
#endif

        // Play: 川辺の中の操作（FirstPersonWalker が読む）
        const Engine::InputActionMapId play = actions.AddMap(GameActions::kPlayMap);
        handles.m_playMap = play;
        const Engine::InputActionId move = actions.AddAction(play, GameActions::kMove, Engine::InputActionKind::Axis2D);
        actions.AddBinding(move, Engine::InputBinding::FromKey(Engine::Key::W, Engine::InputAxisPart::PositiveY));
        actions.AddBinding(move, Engine::InputBinding::FromKey(Engine::Key::S, Engine::InputAxisPart::NegativeY));
        actions.AddBinding(move, Engine::InputBinding::FromKey(Engine::Key::D, Engine::InputAxisPart::PositiveX));
        actions.AddBinding(move, Engine::InputBinding::FromKey(Engine::Key::A, Engine::InputAxisPart::NegativeX));
        actions.AddBinding(move, Engine::InputBinding::FromGamepadStick(Engine::GamepadSide::Left));
        actions.AddBinding(actions.AddAction(play, GameActions::kLook, Engine::InputActionKind::Axis2D), Engine::InputBinding::FromMouseMove());
        actions.AddBinding(actions.AddAction(play, GameActions::kLookStick, Engine::InputActionKind::Axis2D), Engine::InputBinding::FromGamepadStick(Engine::GamepadSide::Right));
        const Engine::InputActionId sit = actions.AddAction(play, GameActions::kSit, Engine::InputActionKind::Button);
        actions.AddBinding(sit, Engine::InputBinding::FromKey(Engine::Key::C));
        actions.AddBinding(sit, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::B));
        const Engine::InputActionId jump = actions.AddAction(play, GameActions::kJump, Engine::InputActionKind::Button);
        actions.AddBinding(jump, Engine::InputBinding::FromKey(Engine::Key::Space));
        actions.AddBinding(jump, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::A));
        const Engine::InputActionId run = actions.AddAction(play, GameActions::kRun, Engine::InputActionKind::Button);
        actions.AddBinding(run, Engine::InputBinding::FromKey(Engine::Key::Shift));
        actions.AddBinding(run, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::LeftStick));
        actions.AddBinding(actions.AddAction(play, GameActions::kCast, Engine::InputActionKind::Button), Engine::InputBinding::FromMouseButton(Engine::MouseButton::Left));
        actions.AddBinding(actions.AddAction(play, GameActions::kRetrieve, Engine::InputActionKind::Button), Engine::InputBinding::FromMouseButton(Engine::MouseButton::Right));
        const Engine::InputActionId interact = actions.AddAction(play, GameActions::kInteract, Engine::InputActionKind::Button);
        actions.AddBinding(interact, Engine::InputBinding::FromKey(Engine::Key::E));
        actions.AddBinding(interact, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::Y));
        const Engine::InputActionId fastForward = actions.AddAction(play, GameActions::kFastForward, Engine::InputActionKind::Button);
        actions.AddBinding(fastForward, Engine::InputBinding::FromKey(Engine::Key::Space));
        actions.AddBinding(fastForward, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::RightShoulder));
        actions.AddBinding(actions.AddAction(play, GameActions::kJournal, Engine::InputActionKind::Button), Engine::InputBinding::FromKey(Engine::Key::J));
        const Engine::InputActionId itemRing = actions.AddAction(play, GameActions::kItemRing, Engine::InputActionKind::Button);
        actions.AddBinding(itemRing, Engine::InputBinding::FromKey(Engine::Key::Tab));
        actions.AddBinding(itemRing, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::LeftShoulder));
        actions.AddBinding(actions.AddAction(play, GameActions::kCaptureMouse, Engine::InputActionKind::Button), Engine::InputBinding::FromMouseButton(Engine::MouseButton::Left));
        actions.AddBinding(actions.AddAction(play, GameActions::kReleaseMouse, Engine::InputActionKind::Button), Engine::InputBinding::FromKey(Engine::Key::Alt));
        actions.SetMapEnabled(play, true);

        // Flow: 場面の流れ（TitleScene、LoadingScene、RiverScene が読む）。パッドは System と重ならないボタンにする
        const Engine::InputActionId startGame = actions.AddAction(flow, GameActions::kStartGame, Engine::InputActionKind::Button);
        // 左クリックでは、タイトルの「始める」のボタンを MenuClick で押す（G01a ③。画面のどこを押しても始まらないように、StartGame からは外した）
        actions.AddBinding(startGame, Engine::InputBinding::FromKey(Engine::Key::Enter));
        actions.AddBinding(startGame, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::X));
        const Engine::InputActionId backToTitle = actions.AddAction(flow, GameActions::kBackToTitle, Engine::InputActionKind::Button);
        actions.AddBinding(backToTitle, Engine::InputBinding::FromKey(Engine::Key::Backspace));
        actions.AddBinding(backToTitle, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::Back));

        // Menu: オプションとタイトルのボタンの操作（いつも有効。替えない。G01a ②・③）
        const Engine::InputActionMapId menu = actions.AddMap(GameActions::kMenuMap);
        actions.AddBinding(actions.AddAction(menu, GameActions::kMenuBack, Engine::InputActionKind::Button), Engine::InputBinding::FromKey(Engine::Key::Escape));
        actions.AddBinding(actions.AddAction(menu, GameActions::kMenuClick, Engine::InputActionKind::Button), Engine::InputBinding::FromMouseButton(Engine::MouseButton::Left));
        // MenuRemove（右ボタン）: キーの割り当ての画面で、札の割り当てを消す（G01a ④。Retrieve の右ボタンとは、開いている間は Play が止まるので重ならない）
        actions.AddBinding(actions.AddAction(menu, GameActions::kMenuRemove, Engine::InputActionKind::Button), Engine::InputBinding::FromMouseButton(Engine::MouseButton::Right));
        return handles;
    }

    Engine::InputBindingRulesDesc MakeBindingRulesDesc() {
        Engine::InputBindingRulesDesc desc;
        // 替えず、保存しない: 画面を戻る Esc・画面の部品を押す左ボタン・札を消す右ボタン（割り当てが壊れても、マウスで戻れて終われるように）、
        // マウスの固定と外す Alt（元の計画 3 節）、エディターの構成だけの F5
        desc.m_fixedActions = { std::string(GameActions::kMenuBack), std::string(GameActions::kMenuClick), std::string(GameActions::kMenuRemove),
            std::string(GameActions::kCaptureMouse), std::string(GameActions::kReleaseMouse), std::string(GameActions::kReloadShaders) };
        // 場面を替える操作には、マウスのボタンを付けない（画面の部品を押すクリックで、場面が替わらないように）
        desc.m_keyboardOnlyActions = { std::string(GameActions::kStartGame), std::string(GameActions::kBackToTitle) };
        // 画面に行が無い（キーもマウスのボタンも無く、替える物が無い）
        desc.m_unlistedActions = { std::string(GameActions::kLook), std::string(GameActions::kLookStick) };
        // 立っている間は跳ぶ、椅子に座っている間は早送り（どちらも既定は Space）
        desc.m_allowedOverlaps = { { std::string(GameActions::kJump), std::string(GameActions::kFastForward) } };
        desc.m_optionsAction = std::string(GameActions::kOptions);
        desc.m_backAction = std::string(GameActions::kMenuBack);
        return desc;
    }

    std::span<const KeyBindingRow> GetBindingRows() { return kRows; }

    std::span<const wchar_t* const> GetBindingPageLabels() { return kPageLabels; }
} // namespace GameInput
