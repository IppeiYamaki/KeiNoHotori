#pragma once

#include <memory>

#include "Engine/Core/IGame.h"
#include "Engine/Platform/InputActions.h"
#include "Game/GameInput.h"
#include "Game/Ui/KeyBindingsPanel.h"
#include "Game/Ui/OptionsPause.h"

namespace Engine {
    class InputBindingRules;
    class InputBindingStore;
} // namespace Engine

class SceneFlow;

/// @brief Game 側の本体。最初の Scene の予約と、Scene をまたぐ Game 側のサービスの所有を行う。
/// @note  Game 側の名前空間はまだ決めていない（FW12-NAM-001）。
class GameMain final : public Engine::IGame {
public:
    GameMain();
    ~GameMain() override;

    [[nodiscard]] bool OnInitialize(Engine::Application& application) override;
    void OnFinalize() override;
    void OnUpdate(float deltaTime) override;

#if ENGINE_DEBUG_TOOLS
    /// @brief 動作確認の「デバッグ」の窓を出す。文字は日本語と英語。並べ方の決まりは GameMain.cpp の OnDebugGui の上に書く。
    void OnDebugGui() override;
#endif

private:
    /// @brief 割り当ての決まりと保存を作り、利用者のフォルダの input_bindings.json を読む（操作の登録の後。G01a ④）。
    /// @note  利用者のフォルダが使えない時は Warn を出し、作らない（キーの割り当ての画面は開けず、既定の割り当てのまま遊べる）。
    void LoadKeyBindings(Engine::Application& application);

    Engine::Application* m_application = nullptr;   ///< 借用。OnInitialize から OnFinalize までの間だけ有効
    std::unique_ptr<SceneFlow> m_sceneFlow;         ///< 場面の流れの Scene を作る口（UI の字体を持つ。OnFinalize で手放す）
    OptionsPause m_optionsPause;                    ///< オプションを開いている間の決まり（OptionsMenu が開閉し、OnUpdate が遊びの組を切り替える。G01a ②）
    GameInputHandles m_input;                       ///< GameInput::RegisterActions が登録した組と操作の持ち手
    std::unique_ptr<Engine::InputBindingRules> m_bindingRules; ///< 割り当てを替える時の決まり（G01a ④）
    std::unique_ptr<Engine::InputBindingStore> m_bindingStore; ///< input_bindings.json（InputActions と SaveStore を借りる。OnFinalize で書いて手放す）
    KeyBindingAccess m_keyBindings;                 ///< 場面に貸す口（SceneFlow::SetKeyBindings）
#if ENGINE_DEBUG_TOOLS
    bool m_isDebugWindowVisible = true; ///< 「デバッグ」の窓を出すか（メニューの帯の「窓 > デバッグ」と、窓の × で切り替える。エンジン化の E0b）
    bool m_isImGuiDemoVisible = false;  ///< ImGui のデモの窓（使い方の手本）を出すか
#endif
};
