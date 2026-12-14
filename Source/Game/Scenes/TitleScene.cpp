#include "Game/Scenes/TitleScene.h"

#include <string>

#include <array>
#include <format>

#include <filesystem>
#include <memory>
#include <string_view>
#include <utility>

#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/Time.h"
#include "Engine/Scene/Components/AudioListener.h"
#include "Engine/Scene/Components/AudioSource.h"
#include "Engine/Scene/Components/CameraComponent.h"
#include "Engine/Scene/Components/UiImage.h"
#include "Engine/Scene/Components/UiText.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/GameActions.h"
#include "Game/GameUi.h"
#include "Game/GameVersion.h"
#include "Game/SceneFlow.h"
#include "Game/Ui/BindingNames.h"
#include "Game/Ui/MenuButtons.h"
#include "Game/Ui/OptionsMenu.h"
#include "Game/Ui/OptionsPause.h"

namespace {
    /// @brief タイトルの曲（Assets からの相対パス）と音量。
    constexpr std::string_view kTitleThemePath = "Sounds/TitleTheme.mp3";
    constexpr float kTitleThemeVolume = 0.18f; // 約 -9 dB（plan_sound_levels.md。ユーザーの言葉「BGMもそうだし全体的に音がでかい」。前は 0.5）
    /// @brief 題の、画面の真ん中からの位置、四角の大きさ、字の大きさ、黒の縁取りの太さ（基準の解像度 1280 × 720 の画素）。
    constexpr Engine::Vector2 kTitlePosition(0.0f, 60.0f);
    constexpr Engine::Vector2 kTitleSize(1000.0f, 80.0f);
    constexpr float kTitleFontSize = 56.0f;
    constexpr float kTitleOutlineWidth = 3.0f;
    /// @brief 「始める」と「オプション」のボタンの y、左右の間、大きさ、字の大きさと色（G01a ③）。
    constexpr float kButtonY = -35.0f;
    constexpr float kButtonOffsetX = 130.0f;
    constexpr Engine::Vector2 kButtonSize(220.0f, 48.0f);
    constexpr float kButtonFontSize = 24.0f;
    const Engine::Vector4 kButtonColor(0.16f, 0.19f, 0.25f, 0.95f);
    const Engine::Vector4 kButtonHoverColor(0.30f, 0.38f, 0.52f, 1.0f);
    /// @brief 案内の、画面の真ん中からの位置、四角の大きさ、字の大きさ。
    constexpr Engine::Vector2 kGuidePosition(0.0f, -88.0f);
    constexpr Engine::Vector2 kGuideSize(1000.0f, 28.0f);
    constexpr float kGuideFontSize = 18.0f;
    /// @brief 操作の一覧（川辺では出さないので、始める前にここで見せる。2026-11-28 の答え A）の、1 行目の位置、行の間、四角の大きさ、字の大きさ。
    constexpr Engine::Vector2 kControlsPosition(0.0f, -130.0f);
    constexpr float kControlsLineSpacing = 30.0f;
    constexpr Engine::Vector2 kControlsSize(1200.0f, 28.0f);
    constexpr float kControlsFontSize = 18.0f;
    /// @brief 始め方の案内（0）と操作の一覧の 3 行（1〜3）を、今の割り当てから作る（G01a ⑤）。替えない操作（マウスの固定のクリック、Alt）と
    ///        パッドの X は、そのまま書く。
    [[nodiscard]] std::array<std::wstring, 4> BuildGuideTexts(const Engine::InputActions& actions) {
        using BindingNames::Click;
        using BindingNames::Primary;
        return {
            std::format(L"{}・パッドの X でも始める　{}: オプション", Primary(actions, GameActions::kStartGame), Primary(actions, GameActions::kOptions)),
            std::format(L"{}: 歩く　{}: 速く　{}: 跳ぶ　{}: 座る　{}: 調べる（椅子・テント・たき火・魚を持ち帰る）", BindingNames::Move(actions),
                Primary(actions, GameActions::kRun), Primary(actions, GameActions::kJump), Primary(actions, GameActions::kSit), Primary(actions, GameActions::kInteract)),
            std::format(L"クリック: マウスで見回す　Alt: マウスを離す　{}: 投げる・合わせる・巻く・放す　{}: 糸を上げる", Click(actions, GameActions::kCast),
                Click(actions, GameActions::kRetrieve)),
            std::format(L"{}（押している間）: 持ち物を替える　{}: 手帳　{}: タイトルへ　{}: オプション", Primary(actions, GameActions::kItemRing),
                Primary(actions, GameActions::kJournal), Primary(actions, GameActions::kBackToTitle), Primary(actions, GameActions::kOptions)),
        };
    }
} // namespace

TitleScene::TitleScene(const SceneFlow& flow) : m_flow(&flow) {}

#if ENGINE_DEBUG_TOOLS
std::unique_ptr<Engine::Scene> TitleScene::CreateFreshCopy() const { return m_flow->CreateTitle(); }
#endif

void TitleScene::OnLoad() {
    // 操作の持ち手（GameInput::RegisterActions が登録した名前で引く。名前は GameActions.h。FW12-INP-001）
    m_startGameAction = GameActions::Find(GetServices().GetInputActions(), GameActions::kStartGame);
    m_clickAction = GameActions::Find(GetServices().GetInputActions(), GameActions::kMenuClick);

    // カメラ（無いと、描く物が無くても「No active CameraComponent」の Warn が出る）。背景の色だけを描く
    Engine::GameObject& camera = CreateObject("TitleCamera");
    camera.AddComponent<Engine::CameraComponent>().SetClearColor(GameUi::kFlowBackgroundColor);
    m_camera = camera.GetHandle();
    // タイトルの曲（2D のループ。OpenTracks の Riverside House をモノラルの MP3 に詰めた物。plan_sounds.md の 29。読めなければ鳴らさない）
    if (std::shared_ptr<const Engine::SoundClip> theme = GetServices().GetAssetManager().LoadSound(std::filesystem::path(kTitleThemePath)); theme != nullptr) {
        camera.AddComponent<Engine::AudioListener>();
        Engine::AudioSource& music = camera.AddComponent<Engine::AudioSource>();
        music.SetClip(std::move(theme));
        music.SetLooping(true);
        music.SetBus(Engine::AudioBus::Music); // 音楽の口（設定の画面 S1 の「音楽」の音量が効くように。plan_sound_levels.md）
        music.SetVolume(kTitleThemeVolume);
        music.SetPlayOnStart(true);
    }

    // 題と案内の字（字体は SceneFlow が持つ物。字体が無い PC では nullptr で、字は出ない）。題は窓の題名と同じ（題名が決まったら GameVersion.h だけを直す）
    Engine::GameObject& title = CreateObject("TitleText");
    Engine::UiText& titleText = GameUi::AddCenteredText(title, m_flow->GetUiFont(), kTitlePosition, kTitleSize, kTitleFontSize);
    titleText.SetOutlineColor(Engine::Vector4(0.0f, 0.0f, 0.0f, 1.0f));
    titleText.SetOutlineWidth(kTitleOutlineWidth);
    titleText.SetText(GameVersion::kGameTitle);
    // 「始める」と「オプション」のボタン（マウスだけで押せる。キーの割り当てが壊れても、オプションの「ゲームを終わる」で終われる。G01a ③）
    m_startButton = AddButton("StartButton", L"始める", -kButtonOffsetX);
    m_optionsButton = AddButton("OptionsButton", L"オプション", kButtonOffsetX);
    // 始め方の案内と、操作の一覧（小さく 3 行。川辺のいつもの案内は消したので、ここで見せる）。字は RefreshGuideTexts が今の割り当てから作る（G01a ⑤）
    Engine::GameObject& guide = CreateObject("GuideText");
    GameUi::AddCenteredText(guide, m_flow->GetUiFont(), kGuidePosition, kGuideSize, kGuideFontSize);
    m_guideTexts[0] = guide.GetHandle();
    for (std::size_t line = 0; line + 1 < m_guideTexts.size(); ++line) {
        Engine::GameObject& controls = CreateObject("ControlsText" + std::to_string(line));
        const Engine::Vector2 position(kControlsPosition.x, kControlsPosition.y - kControlsLineSpacing * static_cast<float>(line));
        GameUi::AddCenteredText(controls, m_flow->GetUiFont(), position, kControlsSize, kControlsFontSize);
        m_guideTexts[line + 1] = controls.GetHandle();
    }
    RefreshGuideTexts();

    // オプション（閉じる・キーの割り当て・ゲームを終わる。時とマウスは触らない。G01a ③）。ボタンと字より後に作るので、上に描く
    if (OptionsPause* const pause = m_flow->FindOptionsPause()) {
        pause->SetBlocked(false);
        camera.AddComponent<OptionsMenu>().Setup(m_flow->GetUiFont(), pause, true, m_flow->FindKeyBindings());
    }

    // 真っ黒から明るくする（明るくし始めるのは次のフレームから）
    m_transition.StartFadeIn();
}

Engine::GameObjectHandle TitleScene::AddButton(std::string_view name, const wchar_t* label, float x) {
    const Engine::Vector2 position(x, kButtonY);
    Engine::GameObject& button = CreateObject(std::string(name));
    Engine::UiImage& image = button.AddComponent<Engine::UiImage>();
    image.SetAnchors(Engine::Vector2(0.5f, 0.5f), Engine::Vector2(0.5f, 0.5f));
    image.SetPivot(Engine::Vector2(0.5f, 0.5f));
    image.SetAnchoredPosition(position);
    image.SetSizeDelta(kButtonSize);
    image.SetColor(kButtonColor);
    Engine::GameObject& text = CreateObject(std::string(name) + "Text");
    Engine::UiText& uiText = GameUi::AddCenteredText(text, m_flow->GetUiFont(), position, kButtonSize, kButtonFontSize);
    uiText.SetText(label);
    uiText.SetOrderInLayer(1); // 地の四角より上に書く
    return button.GetHandle();
}

bool TitleScene::IsHovered(Engine::GameObjectHandle button) const {
    const Engine::GameObject* const object = Resolve(button);
    const Engine::UiImage* const image = object != nullptr ? object->FindComponent<Engine::UiImage>() : nullptr;
    return image != nullptr && image->IsScreenPointInside(GetServices().GetInput().GetMousePosition());
}

void TitleScene::StartGame() {
    m_transition.Start(m_flow->CreateLoading());
    if (OptionsPause* const pause = m_flow->FindOptionsPause()) {
        pause->SetBlocked(true); // 暗くし始めた後は、オプションを開かない
    }
}

void TitleScene::RefreshGuideTexts() {
    const std::array<std::wstring, 4> texts = BuildGuideTexts(GetServices().GetInputActions());
    for (std::size_t index = 0; index < texts.size(); ++index) {
        if (texts[index] == m_guideCache[index]) {
            continue;
        }
        m_guideCache[index] = texts[index];
        if (Engine::GameObject* const object = Resolve(m_guideTexts[index])) {
            object->GetComponent<Engine::UiText>().SetText(texts[index]);
        }
    }
}

void TitleScene::OnUpdate([[maybe_unused]] float deltaTime) {
    RefreshGuideTexts(); // タイトルのオプションでキーを替えた時も、すぐ変わる（毎フレーム作り、違う時だけ書き替える。G01a ⑤ の Q2 の A）
    // オプションを開いている間と、閉じたフレーム（閉じたクリック）は、ボタンを押さない（G01a ③）
    const OptionsPause* const pause = m_flow->FindOptionsPause();
    const bool isMenuActive = pause != nullptr && pause->IsOpenOrClosedAt(Engine::Time::GetFrameCount());
    const bool isStartHovered = !isMenuActive && IsHovered(m_startButton);
    const bool isOptionsHovered = !isMenuActive && IsHovered(m_optionsButton);
    for (const auto& [button, isHovered] : { std::pair{ m_startButton, isStartHovered }, std::pair{ m_optionsButton, isOptionsHovered } }) {
        if (Engine::GameObject* const object = Resolve(button)) {
            object->GetComponent<Engine::UiImage>().SetColor(isHovered ? kButtonHoverColor : kButtonColor);
        }
    }
    // StartGame（Enter、パッドの X）か「始める」のボタン: 暗くしてから LoadingScene へ。「オプション」のボタン: オプションを開く（暗くし始めた後は、もう受けない）
    const Engine::InputActions& actions = GetServices().GetInputActions();
    if (!m_transition.IsStarted() && !isMenuActive) {
        const bool isClicked = actions.IsPressed(m_clickAction);
        if (actions.IsPressed(m_startGameAction) || (isClicked && isStartHovered)) {
            StartGame();
        }
        else if (isClicked && isOptionsHovered) {
            if (Engine::GameObject* const camera = Resolve(m_camera)) {
                if (OptionsMenu* const menu = camera->FindComponent<OptionsMenu>()) {
                    menu->Open();
                }
            }
        }
    }
    m_transition.Update();
}
