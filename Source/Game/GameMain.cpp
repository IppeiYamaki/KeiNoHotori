#include "Game/GameMain.h"

#include <memory>
#include <utility>

#include "Engine/Core/Application.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/InputActions.h"
#include "Engine/Platform/InputBindingRules.h"
#include "Engine/Platform/InputBindingStore.h"
#include "Engine/Platform/SaveStore.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Scene/SceneManager.h"
#include "Engine/Scene/World.h"
#include "Game/GameActions.h"
#include "Game/GameInput.h"
#include "Game/GameUi.h"
#include "Engine/Graphics/MeshPrimitives.h"
#include "Engine/Graphics/ShaderDesc.h"
#include "Game/Fishing/FishingRod.h"
#include "Game/River/ValleyTerrain.h"
#include "Game/SceneFlow.h"

#if ENGINE_DEBUG_TOOLS
#include <cmath>

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/DebugTools/EditorMenu.h"
#include "Engine/DebugTools/ProjectPanel.h"
#include "Engine/Utility/DebugLanguage.h"
#include "ThirdParty/imgui/imgui.h"

namespace {
    /// @brief 音量の欄（0〜1。書式は小数 2 桁）。ドラッグした値も Ctrl+クリックで打った値も 0〜1 に収め（AlwaysClamp）、打った nan は捨てる
    ///        （AlwaysClamp は nan を収めない。範囲の外か nan を AudioSystem のセッターに渡すと、アサートで止まる。ImGuiDebugGui の Edit と同じ形）。
    /// @param label  欄のラベル
    /// @param volume 音量（直したときだけ書き換える）
    /// @return 音量を直したら true
    [[nodiscard]] bool EditVolume(const char* label, float& volume) {
        float edited = volume;
        if (!ImGui::SliderFloat(label, &edited, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp) || !std::isfinite(edited)) {
            return false;
        }
        volume = edited;
        return true;
    }

    /// @brief 0 より大きい値の欄（min〜max に収め、打った nan は捨てる。EditVolume と同じ形）。
    /// @return 直したら true
    [[nodiscard]] bool EditRange(const char* label, float& value, float min, float max, const char* format) {
        float edited = value;
        if (!ImGui::SliderFloat(label, &edited, min, max, format, ImGuiSliderFlags_AlwaysClamp) || !std::isfinite(edited)) {
            return false;
        }
        value = edited;
        return true;
    }

    /// @brief Debug の窓に、音のつまみの見出し（渓流への作り直しの g2-4 の残り。川の音量、足音の音量）を出す（水面の値は ws2 で FW12 の WaterSurface に替えて消した）。
    /// @param tuning   つまみ（SceneFlow の物。RiverAmbience と FirstPersonWalker が音量に、毎フレーム読む）
    /// @param language 文字の言語
    /// @note  保存しない。歩く速さと感度は出さない。決めた値は手の確かめの答えで定数に書き直す。
    void ShowSceneryTuningDebugGui(SceneryTuning& tuning, Engine::DebugLanguage language) {
        if (!ImGui::CollapsingHeader(Engine::SelectDebugText(language, "音のつまみ###Sound tuning", "Sound tuning"))) {
            return;
        }
        static_cast<void>(EditVolume(Engine::SelectDebugText(language, "川の音量###River volume", "River volume"), tuning.m_riverVolume));
        static_cast<void>(EditVolume(Engine::SelectDebugText(language, "足音の音量###Footstep volume", "Footstep volume"), tuning.m_footstepVolume));
        if (ImGui::Button(Engine::SelectDebugText(language, "既定に戻す###Reset tuning", "Reset tuning"))) {
            tuning = SceneryTuning{};
        }
        ImGui::TextDisabled("%s", Engine::SelectDebugText(language, "保存しない", "Not saved"));
    }
} // namespace
#endif

GameMain::GameMain() = default;

GameMain::~GameMain() = default;

bool GameMain::OnInitialize(Engine::Application& application) {
    m_application = &application;
    // Game の操作を登録する（Scene より先。TitleScene、LoadingScene、RiverScene は OnLoad で名前から引く）
    m_input = GameInput::RegisterActions(application.GetInputActions());
    // 替えた割り当て（利用者のフォルダの input_bindings.json）を読む（操作の登録の後、Scene より先。G01a ④）
    LoadKeyBindings(application);
#if ENGINE_DEBUG_TOOLS
    // 「デバッグ」の窓の場所は、既定の配置では右の下（インスペクターの下。8c-1）、4 列の配置では真ん中の右の列の下の先頭のタブ（9l。ID は題名の ### の後ろ）
    application.GetDebugImGuiSystem().RegisterDefaultDock("Debug", Engine::DebugDockArea::RightBottom);
    // メニューの帯の「窓」に、Game の窓（「デバッグ」と ImGui のデモ）を足す（Engine の窓の後。エンジン化の E0b の問 M5 の A）
    Engine::EditorMenu& editorMenu = application.GetDebugImGuiSystem().GetEditorMenu();
    editorMenu.AddItem({ .m_menu = Engine::EditorMenuKind::Window, .m_label = "デバッグ", .m_labelEnglish = "Debug", .m_order = 200, .m_hasSeparatorBefore = true,
        .m_onSelected = [this] { m_isDebugWindowVisible = !m_isDebugWindowVisible; }, .m_isChecked = [this] { return m_isDebugWindowVisible; } });
    editorMenu.AddItem({ .m_menu = Engine::EditorMenuKind::Window, .m_label = "ImGui のデモ", .m_labelEnglish = "ImGui demo", .m_order = 210,
        .m_onSelected = [this] { m_isImGuiDemoVisible = !m_isImGuiDemoVisible; }, .m_isChecked = [this] { return m_isImGuiDemoVisible; } });
#endif
    // UI の字体（各 Scene が使う。SceneFlow が持つので、Scene を切り替えても字のアトラスを作り直さない。無い PC では Error が 1 回出て nullptr）
    std::shared_ptr<Engine::Font> uiFont = application.GetAssetManager().LoadFont(GameUi::kFontFamily);
    // 場面の流れ（TitleScene → LoadingScene → RiverScene → TitleScene）の Scene を作る口。最初の Scene は TitleScene
    // 谷の地形の材料（試作の書き出しから、64 枡の塊の Mesh を作る。読めなくても起動は続け、RiverScene が知らせの字を出す）
    std::shared_ptr<const ValleyTerrain> valley = TryCreateValleyTerrain(application.GetGraphicsDevice(),
        application.GetRenderSystem().GetStandardShader(Engine::StandardShader::Terrain), application.GetAssetManager().GetProjectAssetRoot() / "Valley");
    // 竿・糸・浮き・波紋の形（置くときに拡大縮小する。釣りを戻す段）
    std::shared_ptr<FishingVisuals> fishingVisuals = CreateFishingVisuals(application.GetGraphicsDevice(), application.GetRenderSystem().GetStandardShader(Engine::StandardShader::Pbr));
    // モデル（キャンプの道具）の材質は標準の Pbr で描く
    m_sceneFlow = std::make_unique<SceneFlow>(std::move(uiFont), std::move(valley), std::move(fishingVisuals),
        application.GetRenderSystem().GetStandardShader(Engine::StandardShader::Pbr));
    m_sceneFlow->SetOptionsPause(&m_optionsPause);
    m_sceneFlow->SetKeyBindings(m_keyBindings.IsReady() ? &m_keyBindings : nullptr);
    application.GetWorld().GetSceneManager().Request(m_sceneFlow->CreateTitle());
#if ENGINE_DEBUG_TOOLS
    // プロジェクトの窓の「場面（C++ のクラス）」に、流れの 3 つを並べる（「この場面に切り替える」で、作った Scene を SceneManager::Request に渡す。
    // 切り替えの予約が残っている間は押せない。8c-3）。項目の関数は m_sceneFlow と SceneManager を借りるので、OnFinalize で消す
    Engine::SceneManager& sceneManager = application.GetWorld().GetSceneManager();
    const auto canSwitch = [&sceneManager] { return !sceneManager.HasPendingRequest(); };
    Engine::ProjectPanel& projectPanel = application.GetProjectPanel();
    projectPanel.AddSceneItem({ "TitleScene", "Source/Game/Scenes/TitleScene.h", [this, &sceneManager] { sceneManager.Request(m_sceneFlow->CreateTitle()); }, canSwitch });
    projectPanel.AddSceneItem({ "LoadingScene", "Source/Game/Scenes/LoadingScene.h", [this, &sceneManager] { sceneManager.Request(m_sceneFlow->CreateLoading()); }, canSwitch });
    projectPanel.AddSceneItem({ "RiverScene", "Source/Game/Scenes/RiverScene.h", [this, &sceneManager] { sceneManager.Request(m_sceneFlow->CreateRiver(false)); }, canSwitch });
#endif
    return true;
}

void GameMain::OnFinalize() {
    // 設定（窓の大きさ、音量、言語など）を、利用者のフォルダの settings.json に残す（書く時は Game が決める。8b。書けなければ Error のログ）
    m_application->SaveSettings();
    // キーの割り当てを input_bindings.json に残す（閉じた時にも書いている。書けなければ SaveStore が Error を出す。G01a ④）。借りている InputActions と
    // SaveStore より先に手放す
    if (m_bindingStore != nullptr) {
        static_cast<void>(m_bindingStore->TrySave());
    }
    m_keyBindings = KeyBindingAccess{};
    m_bindingStore.reset();
    m_bindingRules.reset();
#if ENGINE_DEBUG_TOOLS
    // プロジェクトの窓の場面の項目は、m_sceneFlow と SceneManager を借りているので、先に消す
    m_application->GetProjectPanel().ClearSceneItems();
#endif
    // 場面の流れの口が持つ UI の字体を手放す（Scene は World の Finalize で下りた後。AssetManager と GraphicsDevice の Finalize の前）
    m_sceneFlow.reset();
    m_application = nullptr;
}

void GameMain::LoadKeyBindings(Engine::Application& application) {
    Engine::SaveStore& saveStore = application.GetSaveStore();
    if (!saveStore.IsInitialized()) {
        ENGINE_LOG_WARN("GameMain could not use the user data folder. The key bindings stay the defaults and cannot be changed.");
        return;
    }
    Engine::InputActions& actions = application.GetInputActions();
    m_bindingRules = std::make_unique<Engine::InputBindingRules>(GameInput::MakeBindingRulesDesc());
    m_bindingStore = std::make_unique<Engine::InputBindingStore>(actions, saveStore, *m_bindingRules);
    m_bindingStore->CaptureDefaults();
    // 読めない値・壊れたファイルは、InputBindingStore と SaveStore が Warn か Error を出し、その分を既定にしてある（画面には出さない。主の答え Q3 の A）
    static_cast<void>(m_bindingStore->Load());
    m_keyBindings = KeyBindingAccess{ &actions, m_bindingRules.get(), m_bindingStore.get() };
}

void GameMain::OnUpdate([[maybe_unused]] float deltaTime) {
    // 操作は InputActions の名前で読む（キーとパッドの割り当ては GameInput::RegisterActions にだけ書く。FW12-INP-001）
    // オプションを開いている間は、遊びの操作の組（Play と Flow）を止める（無効にしたフレームに押していた操作は「離された」になる。G01a ②）
    Engine::InputActions& mutableActions = m_application->GetInputActions();
    const bool shouldEnablePlay = m_optionsPause.ShouldEnablePlayInput();
    for (const Engine::InputActionMapId map : { m_input.m_playMap, m_input.m_flowMap }) {
        if (mutableActions.IsMapEnabled(map) != shouldEnablePlay) {
            mutableActions.SetMapEnabled(map, shouldEnablePlay);
        }
    }
    const Engine::InputActions& actions = mutableActions;
    // オプションの「ゲームを終わる」（G01a ③）: 今のフレームの終わりで終わる（セーブは RiverScene::OnUnload。今までの Esc と同じ道）
    if (m_optionsPause.ConsumeQuitRequest()) {
        m_application->RequestQuit();
    }
    // Screenshot（F9、パッドの Start）: 画面を PNG に撮る（実行ファイルの隣の Screenshots/。Debug と Release）
    if (actions.IsPressed(m_input.m_screenshotAction)) {
        m_application->RequestScreenshot();
    }
    // ToggleFullscreen（F11。8d）: 全画面（枠なしの最大化）にするか戻す（Debug と Release。Alt+Enter と同じ）
    if (actions.IsPressed(m_input.m_toggleFullscreenAction)) {
        m_application->SetFullscreen(!m_application->IsFullscreen());
    }
#if ENGINE_DEBUG_TOOLS
    // ReloadShaders（F5）: Engine の標準のシェーダーと Game のシェーダー（8h）を、元の .hlsl から読み直す（Debug と Development。「資産」のメニューの読み直しと同じ）
    if (actions.IsPressed(m_input.m_reloadShadersAction)) {
        m_application->RequestShaderReload();
    }
#endif
}

#if ENGINE_DEBUG_TOOLS
// 「デバッグ」の窓には、ゲームだけの項目（FPS、キーボード、音のつまみ）を出す。入力・音・時間・画面・描画・保存・シェーダーは、Engine の窓とメニューにある。
// 機能ごとの見出しは、1 機能 1 関数にして CollapsingHeader で包み、閉じて始める
void GameMain::OnDebugGui() {
    Engine::DebugImGuiSystem& debugImGuiSystem = m_application->GetDebugImGuiSystem();
    const Engine::DebugLanguage language = debugImGuiSystem.GetLanguage();
    // 置き場所は既定の配置（右の下。OnInitialize で登録した。8c-1）。外して浮かせた位置は imgui.ini に残る
    // 窓の題名とラベルは "<日本語>###<英語>" と "<英語>" で書く（ID は ### の後ろの英語なので、切り替えても窓の配置が変わらない）
    // 窓を消している間（メニューの帯の「窓 > デバッグ」か、窓の ×）は Begin も End も呼ばない
    const bool isDebugWindowShown = m_isDebugWindowVisible;
    if (isDebugWindowShown && ImGui::Begin(Engine::SelectDebugText(language, "デバッグ###Debug", "Debug"), &m_isDebugWindowVisible)) {
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::Text("FPS: %.1f (%.2f ms)", io.Framerate, io.Framerate > 0.0f ? 1000.0f / io.Framerate : 0.0f);
        const bool isCaptured = m_application->GetInput().IsCaptured();
        ImGui::Text("%s: %s", Engine::SelectDebugText(language, "ImGui がキーボードを使用中", "Keyboard captured"),
            isCaptured ? Engine::SelectDebugText(language, "はい", "yes") : Engine::SelectDebugText(language, "いいえ", "no"));
        ShowSceneryTuningDebugGui(m_sceneFlow->GetMutableTuning(), language);
    }
    if (isDebugWindowShown) {
        ImGui::End();
    }
    if (m_isImGuiDemoVisible) {
        ImGui::ShowDemoWindow(&m_isImGuiDemoVisible);
    }
}
#endif
