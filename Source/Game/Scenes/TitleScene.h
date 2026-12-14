#pragma once

#include <array>
#include <string>
#include <string_view>

#include "Engine/Platform/InputActions.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/SceneTransition.h"

class SceneFlow;

/// @brief タイトルの Scene（FW12 の見本の TitleScene（8e の ④）を写して、ゲームの物にした。F1）。カメラ、題、案内の字を置き、真っ黒から明るくする（SceneTransition）。
/// @note  「始める」のボタン（操作 MenuClick）か、操作 StartGame（Enter、パッドの X）で暗くしてから LoadingScene へ切り替える。
///        「オプション」のボタンか Esc（操作 Options）で、オプション（OptionsMenu。閉じる・ゲームを終わる）を開く（G01a ③）。オプションを開いている間と、
///        閉じたフレームは、ボタンを押さない。RiverScene と LoadingScene の BackToTitle（Backspace、パッドの Back）から来る。起動したときの最初の Scene。
class TitleScene final : public Engine::Scene {
public:
    /// @param flow Scene を作る口（借用。GameMain が持ち、この Scene より長く生きる）
    explicit TitleScene(const SceneFlow& flow);

private:
    void OnLoad() override;
#if ENGINE_DEBUG_TOOLS
    /// @brief □（停止）で作り直す TitleScene（8c-2b）。
    [[nodiscard]] std::unique_ptr<Engine::Scene> CreateFreshCopy() const override;
#endif
    void OnUpdate(float deltaTime) override;
    /// @brief ボタンを 1 つ足す（地の四角と字）。
    /// @return 地の四角の GameObject（当たりもこれで見る）
    [[nodiscard]] Engine::GameObjectHandle AddButton(std::string_view name, const wchar_t* label, float x);
    /// @brief マウスがボタンの上にいるか。
    [[nodiscard]] bool IsHovered(Engine::GameObjectHandle button) const;
    /// @brief 暗くし始めて、オプションを開けなくする。
    void StartGame();
    /// @brief 案内と操作の一覧の字を、今の割り当てから作り、前と違う字だけを書き替える（タイトルのオプションでキーを替えた時も、すぐ変わる。G01a ⑤）。
    void RefreshGuideTexts();

    const SceneFlow* m_flow = nullptr;             ///< 借用（GameMain が持つ）
    Engine::SceneTransition m_transition{ *this }; ///< 黒から明るくし、StartGame で暗くしてから LoadingScene へ移る手順
    Engine::InputActionId m_startGameAction;       ///< 操作 StartGame（OnLoad で GameActions.h の名前で引く）
    Engine::InputActionId m_clickAction;           ///< 操作 MenuClick（左ボタン。ボタンを押す）
    Engine::GameObjectHandle m_startButton;        ///< 「始める」のボタン
    Engine::GameObjectHandle m_optionsButton;      ///< 「オプション」のボタン
    Engine::GameObjectHandle m_camera;             ///< カメラ（OptionsMenu を付ける）
    std::array<Engine::GameObjectHandle, 4> m_guideTexts; ///< 始め方の案内と、操作の一覧の 3 行
    std::array<std::wstring, 4> m_guideCache;      ///< 今出している字（違う時だけ SetText する）
};
