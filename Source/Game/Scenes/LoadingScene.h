#pragma once

#include <cstdint>
#include <limits>

#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Engine/Platform/InputActions.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/SceneTransition.h"

class SceneFlow;

/// @brief 読み込み中の Scene（FW12 の見本の LoadingScene（8e の ④）を写して、ゲームの物にした。F1）。OnLoad で RiverScene の資産を裏で読み始め
///        （AssetManager::RequestPreload。RiverScene::CollectPreloadRequests）、進み具合のバーと件数、回る印（主のスレッドのフレームが進んでいることを見る）を出し、
///        済んだら暗くしてから RiverScene へ切り替える（持ち手を付けて頼むので、RiverScene の OnLoad の Load* はキャッシュに当たる）。
/// @note  操作 BackToTitle（Backspace、パッドの Back）で持ち手を手放して（まだ始めていない仕事は次の AssetManager::Update で取り消される）、暗くしてから
///        TitleScene へ戻る。手元の資産は小さいので、Debug の資産の窓の「読み込みを遅くする」で、バーが進む様子を見る。
class LoadingScene final : public Engine::Scene {
public:
    /// @param flow Scene を作る口（借用。GameMain が持ち、この Scene より長く生きる）
    explicit LoadingScene(const SceneFlow& flow);

private:
    void OnLoad() override;
#if ENGINE_DEBUG_TOOLS
    /// @brief □（停止）で作り直す LoadingScene（8c-2b）。
    [[nodiscard]] std::unique_ptr<Engine::Scene> CreateFreshCopy() const override;
#endif
    void OnUpdate(float deltaTime) override;

    /// @brief バーの長さと件数の字を、裏読みの進み具合に合わせる（件数が変わったときだけ字を書き直す）。
    void UpdateProgress();

    const SceneFlow* m_flow = nullptr;                                               ///< 借用（GameMain が持つ）
    Engine::SceneTransition m_transition{ *this };                                   ///< 黒から明るくし、暗くしてから RiverScene か TitleScene へ移る手順
    Engine::PreloadHandle m_preload;                                                 ///< RiverScene の資産の裏読み（済んだら切り替えに渡す。BackToTitle で手放す）
    Engine::InputActionId m_backToTitleAction;                                       ///< 操作 BackToTitle（OnLoad で GameActions.h の名前で引く）
    Engine::GameObjectHandle m_barFill;                                              ///< バーの済んだ分（UiImage の幅を変える）
    Engine::GameObjectHandle m_countText;                                            ///< 件数の字（UiText）
    Engine::GameObjectHandle m_spinner;                                              ///< 回る印（UiImage の回転を変える）
    std::uint32_t m_shownCompletedCount = std::numeric_limits<std::uint32_t>::max(); ///< 字に出している済んだ数（変わったときだけ書き直す）
    float m_spinnerRadians = 0.0f;                                                   ///< 回る印の角度
};
