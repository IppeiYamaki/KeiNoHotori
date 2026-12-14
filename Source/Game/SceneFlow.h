#pragma once

#include <memory>

#include "Engine/Scene/Scene.h" // Create* が std::unique_ptr<Engine::Scene> を値で返すので、呼ぶ側で消せるように型を見せる
#include "Game/SceneryTuning.h"

namespace Engine {
    class Font;
    class Shader;
} // namespace Engine

class OptionsPause;
struct KeyBindingAccess;
struct FishingVisuals;
struct ValleyTerrain;

/// @brief 場面の流れ（TitleScene → LoadingScene → RiverScene → TitleScene）の Scene を作る口。GameMain が持ち、各 Scene に借用で渡す。
/// @note  FW12 の見本の SceneFlow（8e の ④）を写して、ゲームの流れにした（F1）。UI の字体（GameUi::kFontFamily）の Font を持つ（AssetManager は Font を
///        weak_ptr で覚えるので、Scene ごとに LoadFont すると、切り替えのたびに字のアトラスを作り直すため）。GPU の物を持つので、GameMain::OnFinalize で
///        手放す（World の Finalize の後なので Scene はもう無く、GraphicsDevice の Finalize の前）。
class SceneFlow final {
public:
    /// @param uiFont UI の字体（GameUi::kFontFamily を LoadFont した物。nullptr なら字は出ない）
    /// @param valley 谷の地形の材料（作れなかったときは nullptr で、RiverScene は知らせの字を出す）
    /// @param fishingVisuals 仮の竿・糸・浮きの形
    /// @param modelShader モデル（キャンプの道具）の材質のシェーダー（標準の Pbr）
    SceneFlow(std::shared_ptr<Engine::Font> uiFont, std::shared_ptr<const ValleyTerrain> valley, std::shared_ptr<const FishingVisuals> fishingVisuals,
        std::shared_ptr<Engine::Shader> modelShader);
    ~SceneFlow();
    SceneFlow(const SceneFlow&) = delete;
    SceneFlow& operator=(const SceneFlow&) = delete;

    /// @brief TitleScene を作る（操作 StartGame で LoadingScene へ）。
    /// @return 作った TitleScene（RequestScene に渡す）
    [[nodiscard]] std::unique_ptr<Engine::Scene> CreateTitle() const;

    /// @brief LoadingScene を作る（RiverScene の資産を裏で読み、済んだら RiverScene へ。操作 BackToTitle で TitleScene へ）。
    /// @return 作った LoadingScene（RequestScene に渡す）
    [[nodiscard]] std::unique_ptr<Engine::Scene> CreateLoading() const;

    /// @brief RiverScene を作る。
    /// @param shouldFadeIn 黒から明るくするか（LoadingScene から来たとき true）
    /// @return 作った RiverScene（RequestScene に渡す）
    [[nodiscard]] std::unique_ptr<Engine::Scene> CreateRiver(bool shouldFadeIn) const;

    /// @brief UI の字体（各 Scene の UiText に渡す）。
    /// @return Font（字体が無い PC では nullptr）
    [[nodiscard]] const std::shared_ptr<Engine::Font>& GetUiFont() const { return m_uiFont; }

    /// @brief 谷の地形の材料。
    /// @return 材料（作れなかったときは nullptr）
    [[nodiscard]] const ValleyTerrain* FindValley() const { return m_valley.get(); }

    /// @brief 仮の竿・糸・浮きの形。
    /// @return 形（作れなかった Mesh は nullptr のまま）
    [[nodiscard]] const FishingVisuals* FindFishingVisuals() const { return m_fishingVisuals.get(); }

    /// @brief モデル（キャンプの道具）の材質のシェーダー（標準の Pbr）。
    [[nodiscard]] const std::shared_ptr<Engine::Shader>& GetModelShader() const { return m_modelShader; }

    /// @brief 手の確かめの景色のつまみ（渓流への作り直しの g2-4。Scene と Component は借用で読む。Scene を作り直しても値は残り、保存はしない）。
    [[nodiscard]] const SceneryTuning& GetTuning() const { return m_tuning; }
    /// @brief つまみを直す口（GameMain の「デバッグ」の窓が使う）。
    [[nodiscard]] SceneryTuning& GetMutableTuning() { return m_tuning; }
    /// @brief オプションを開いている間の決まり（GameMain が持つ物を借りる。RiverScene の OptionsMenu が開閉する。G01a ②）。
    void SetOptionsPause(OptionsPause* pause) { m_optionsPause = pause; }
    /// @return 決まり（GameMain が渡す前は nullptr。const の SceneFlow からも、開閉のために書ける持ち手を返す）
    [[nodiscard]] OptionsPause* FindOptionsPause() const { return m_optionsPause; }
    /// @brief キーの割り当てを替える口（GameMain が持つ物を借りる。OptionsMenu が KeyBindingsPanel に渡す。G01a ④）。
    void SetKeyBindings(const KeyBindingAccess* keyBindings) { m_keyBindings = keyBindings; }
    /// @return 口（GameMain が渡す前と、利用者のフォルダが使えない時は nullptr）
    [[nodiscard]] const KeyBindingAccess* FindKeyBindings() const { return m_keyBindings; }

private:
    std::shared_ptr<Engine::Font> m_uiFont;
    std::shared_ptr<const ValleyTerrain> m_valley; ///< 谷の地形の材料（GraphicsDevice の Finalize の前に SceneFlow ごと手放す）
    std::shared_ptr<const FishingVisuals> m_fishingVisuals; ///< 仮の竿・糸・浮きの形（同じ）
    std::shared_ptr<Engine::Shader> m_modelShader;          ///< モデルの材質のシェーダー（同じ）
    SceneryTuning m_tuning;                                 ///< 手の確かめの景色のつまみ
    OptionsPause* m_optionsPause = nullptr;                 ///< 借用（GameMain が持つ）
    const KeyBindingAccess* m_keyBindings = nullptr;        ///< 借用（GameMain が持つ）
};
