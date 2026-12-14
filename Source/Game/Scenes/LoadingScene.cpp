#include "Game/Scenes/LoadingScene.h"

#include <cmath>
#include <format>
#include <memory>
#include <vector>

#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Scene/Components/CameraComponent.h"
#include "Engine/Scene/Components/UiImage.h"
#include "Engine/Scene/Components/UiText.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/GameActions.h"
#include "Game/GameUi.h"
#include "Game/SceneFlow.h"
#include "Game/Scenes/RiverScene.h"

namespace {
    /// @brief 「読み込み中」の字の、画面の真ん中からの位置、四角の大きさ、字の大きさ（基準の解像度 1280 × 720 の画素）。
    constexpr Engine::Vector2 kLabelPosition(0.0f, 50.0f);
    constexpr Engine::Vector2 kLabelSize(800.0f, 44.0f);
    constexpr float kLabelFontSize = 30.0f;
    /// @brief バーの、画面の真ん中からの位置と大きさ、地の色と済んだ分の色。
    constexpr Engine::Vector2 kBarPosition(0.0f, -10.0f);
    constexpr Engine::Vector2 kBarSize(640.0f, 16.0f);
    constexpr Engine::Vector4 kBarBackColor(0.25f, 0.28f, 0.35f, 1.0f);
    constexpr Engine::Vector4 kBarFillColor(0.85f, 0.90f, 1.0f, 1.0f);
    /// @brief 件数の字の、画面の真ん中からの位置、四角の大きさ、字の大きさ。
    constexpr Engine::Vector2 kCountPosition(0.0f, -50.0f);
    constexpr Engine::Vector2 kCountSize(800.0f, 32.0f);
    constexpr float kCountFontSize = 22.0f;
    /// @brief 回る印の、右下の角からの位置、大きさ、色、回る速さ（ラジアン毎秒）。
    constexpr Engine::Vector2 kSpinnerPosition(-80.0f, 80.0f);
    constexpr Engine::Vector2 kSpinnerSize(40.0f, 40.0f);
    constexpr Engine::Vector4 kSpinnerColor(0.85f, 0.90f, 1.0f, 1.0f);
    constexpr float kSpinnerRadiansPerSecond = 4.0f;
} // namespace

LoadingScene::LoadingScene(const SceneFlow& flow) : m_flow(&flow) {}

#if ENGINE_DEBUG_TOOLS
std::unique_ptr<Engine::Scene> LoadingScene::CreateFreshCopy() const { return m_flow->CreateLoading(); }
#endif

void LoadingScene::OnLoad() {
    // 操作の持ち手（GameInput::RegisterActions が登録した名前で引く。名前は GameActions.h。FW12-INP-001）
    m_backToTitleAction = GameActions::Find(GetServices().GetInputActions(), GameActions::kBackToTitle);

    // RiverScene の資産を裏で読み始める（ファイルを読んで解くのは働き手のスレッド、資源にするのは毎フレームの AssetManager::Update）
    const std::vector<Engine::AssetRequest> requests = RiverScene::CollectPreloadRequests();
    m_preload = GetServices().GetAssetManager().RequestPreload(requests);

    // カメラ（無いと「No active CameraComponent」の Warn が出る）。背景の色だけを描く
    Engine::GameObject& camera = CreateObject("LoadingCamera");
    camera.AddComponent<Engine::CameraComponent>().SetClearColor(GameUi::kFlowBackgroundColor);

    // 「読み込み中」と件数の字（字体は SceneFlow が持つ物）
    const std::shared_ptr<Engine::Font>& font = m_flow->GetUiFont();
    Engine::GameObject& label = CreateObject("LoadingLabel");
    GameUi::AddCenteredText(label, font, kLabelPosition, kLabelSize, kLabelFontSize).SetText(L"読み込み中");
    Engine::GameObject& count = CreateObject("LoadingCount");
    GameUi::AddCenteredText(count, font, kCountPosition, kCountSize, kCountFontSize);
    m_countText = count.GetHandle();

    // バー: 地（全体の長さ）と、済んだ分（左の端から伸ばす。幅は UpdateProgress が変える）
    Engine::GameObject& barBack = CreateObject("LoadingBarBack");
    Engine::UiImage& backImage = barBack.AddComponent<Engine::UiImage>();
    backImage.SetAnchors(Engine::Vector2(0.5f, 0.5f), Engine::Vector2(0.5f, 0.5f));
    backImage.SetPivot(Engine::Vector2(0.5f, 0.5f));
    backImage.SetAnchoredPosition(kBarPosition);
    backImage.SetSizeDelta(kBarSize);
    backImage.SetColor(kBarBackColor);
    Engine::GameObject& barFill = CreateObject("LoadingBarFill");
    Engine::UiImage& fillImage = barFill.AddComponent<Engine::UiImage>();
    fillImage.SetAnchors(Engine::Vector2(0.5f, 0.5f), Engine::Vector2(0.5f, 0.5f));
    fillImage.SetPivot(Engine::Vector2(0.0f, 0.5f));
    fillImage.SetAnchoredPosition(Engine::Vector2(kBarPosition.x - kBarSize.x * 0.5f, kBarPosition.y));
    fillImage.SetSizeDelta(Engine::Vector2(0.0f, kBarSize.y));
    fillImage.SetColor(kBarFillColor);
    fillImage.SetOrderInLayer(1); // 地より上に描く
    m_barFill = barFill.GetHandle();

    // 回る印（右下。主のスレッドのフレームが進んでいることを見る）
    Engine::GameObject& spinner = CreateObject("LoadingSpinner");
    Engine::UiImage& spinnerImage = spinner.AddComponent<Engine::UiImage>();
    spinnerImage.SetAnchors(Engine::Vector2(1.0f, 0.0f), Engine::Vector2(1.0f, 0.0f));
    spinnerImage.SetPivot(Engine::Vector2(0.5f, 0.5f));
    spinnerImage.SetAnchoredPosition(kSpinnerPosition);
    spinnerImage.SetSizeDelta(kSpinnerSize);
    spinnerImage.SetColor(kSpinnerColor);
    m_spinner = spinner.GetHandle();

    UpdateProgress();
    // 真っ黒から明るくする（明るくし始めるのは次のフレームから）
    m_transition.StartFadeIn();
}

void LoadingScene::OnUpdate(float deltaTime) {
    // 回る印（裏読みの間も、主のスレッドのフレームが進んでいることを見る）。時間の倍率を掛けた時間で回すので、Debug の「デバッグ」の窓の「時間」で
    // 倍率を 0 にすると、フレームが進んでいても印は止まる（裏読みと ScreenFade は倍率に関わらず進む）
    m_spinnerRadians = std::fmod(m_spinnerRadians + kSpinnerRadiansPerSecond * deltaTime, 2.0f * Engine::Math::kPi);
    if (Engine::GameObject* spinner = Resolve(m_spinner)) {
        spinner->GetComponent<Engine::UiImage>().SetRotation(m_spinnerRadians);
    }
    UpdateProgress();

    if (!m_transition.IsStarted()) {
        if (GetServices().GetInputActions().IsPressed(m_backToTitleAction)) {
            // BackToTitle（Backspace、パッドの Back）: 持ち手を手放して（まだ始めていない仕事は、次の AssetManager::Update で取り消される）TitleScene へ
            m_preload = Engine::PreloadHandle();
            m_transition.Start(m_flow->CreateTitle());
        }
        else if (m_preload.IsComplete()) {
            // 済んだら暗くしてから RiverScene へ（持ち手を付けて頼むので、RiverScene の OnLoad の Load* はキャッシュに当たる）。RiverScene は黒から明るくする
            m_transition.Start(m_flow->CreateRiver(true), m_preload);
        }
    }
    m_transition.Update();
}

void LoadingScene::UpdateProgress() {
    // 持ち手を手放した後（BackToTitle）は書き換えない（空の持ち手の進み具合は 0 / 0 で、バーが満ちて見える）
    if (!m_preload.IsValid()) {
        return;
    }
    const Engine::PreloadProgress progress = m_preload.GetProgress();
    if (Engine::GameObject* barFill = Resolve(m_barFill)) {
        barFill->GetComponent<Engine::UiImage>().SetSizeDelta(Engine::Vector2(kBarSize.x * progress.GetRatio(), kBarSize.y));
    }
    if (progress.m_completedCount == m_shownCompletedCount) {
        return;
    }
    m_shownCompletedCount = progress.m_completedCount;
    if (Engine::GameObject* count = Resolve(m_countText)) {
        count->GetComponent<Engine::UiText>().SetText(std::format(L"{} / {}", progress.m_completedCount, progress.m_totalCount));
    }
}
