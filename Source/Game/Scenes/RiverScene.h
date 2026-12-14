#pragma once

#include <memory>
#include <vector>

#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Engine/Platform/InputActions.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/SceneTransition.h"
#include "Game/Day/GameSave.h"
#include "Game/Sounds/GameSounds.h"

class SceneFlow;

namespace Engine {
    class Material;
    class UiText;
} // namespace Engine

/// @brief 川辺の Scene（ゲームの本編）。試作の谷の地形（仮の塗り分け）と、拠点に立つカメラ、空、日の光を置く（F2 の段 a）。
/// @note  操作 BackToTitle（Backspace、パッドの Back）で、暗くしてから TitleScene へ戻る。
class RiverScene final : public Engine::Scene {
public:
    /// @brief この Scene の資産の裏読みの頼み（LoadingScene が AssetManager::RequestPreload に渡す。拠点のキャンプの道具のモデル）。
    [[nodiscard]] static std::vector<Engine::AssetRequest> CollectPreloadRequests();

    /// @param flow         Scene を作る口（借用。GameMain が持ち、この Scene より長く生きる）
    /// @param shouldFadeIn 黒から明るくするか（LoadingScene から来たとき true）
    RiverScene(const SceneFlow& flow, bool shouldFadeIn);

private:
    void OnLoad() override;
#if ENGINE_DEBUG_TOOLS
    /// @brief □（停止）で作り直す RiverScene（8c-2b。黒から明るくしない）。
    [[nodiscard]] std::unique_ptr<Engine::Scene> CreateFreshCopy() const override;
#endif
    void OnUpdate(float deltaTime) override;
    void OnUnload() override;

    /// @brief 今の日・時刻・立つ所・持ち物を、セーブに書く（テントで眠った時と、Scene を下ろす時。d5）。
    void WriteSave();

    const SceneFlow* m_flow = nullptr;             ///< 借用（GameMain が持つ）
    Engine::SceneTransition m_transition{ *this }; ///< 黒から明るくし、BackToTitle で暗くしてから TitleScene へ移る手順
    Engine::InputActionId m_backToTitleAction;     ///< 操作 BackToTitle（OnLoad で GameActions.h の名前で引く）
    bool m_shouldFadeIn = false;                   ///< 黒から明るくするか
    GameSounds m_sounds;                           ///< 仮の音（OnLoad で読む。足音の Component が借りる）
    Engine::GameObjectHandle m_camera;
    Engine::GameObjectHandle m_dayClock;         ///< 1 日の流れ（セーブに時刻を書く。d5）
    GameSaveData m_save;                         ///< 開いた時に読んだセーブ（無ければ既定の値。d5）           ///< 竿の付いたカメラ（釣りの案内を読む。竿が無ければ空）
    Engine::UiText* m_fishingGuide = nullptr;    ///< 物の所の案内の字（画面の下の真ん中。借用。Scene の GameObject が持つ）
    Engine::UiText* m_itemGuide = nullptr;       ///< 持ち物と早送りの案内の字（画面の左下の端。借用。S5a）
    Engine::GameObjectHandle m_objectGuide;      ///< 物の所の案内の 3D の字（WorldText を付けた GameObject。S5b）
};
