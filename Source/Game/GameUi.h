#pragma once

#include <memory>

#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Font;
    class GameObject;
    class UiText;
} // namespace Engine

/// @brief ゲームの Scene（TitleScene、LoadingScene、RiverScene）の UI が分け合う値と手伝い。
/// @note  FW12 の見本の SampleUi（8e の ④）を写して、ゲームの物にした（F1）。Game 側の名前空間はまだ決めていない（FW12-NAM-001）ので、GameActions と同じく、
///        Game の中の小さい名前空間にまとめる。
namespace GameUi {
    /// @brief UI の字（UiText）の字体（Windows のシステムのフォント）。GameMain が OnInitialize で 1 回 LoadFont し、SceneFlow が持って各 Scene に渡す
    ///        （無い PC では LoadFont が Error を出して nullptr を返し、字は出ない。ほかの UI は動く）。
    inline constexpr const wchar_t* kFontFamily = L"Yu Gothic UI";

    /// @brief TitleScene と LoadingScene の背景の色（カメラの消す色。暗い紺）。
    inline constexpr Engine::Vector4 kFlowBackgroundColor(0.08f, 0.10f, 0.16f, 1.0f);

    /// @brief 画面の真ん中を基準に、真ん中の揃えで、折り返さない字の UiText を足す（字は呼ぶ側が SetText で入れる）。
    /// @param gameObject 字を付ける GameObject
    /// @param font       字体（nullptr なら字は出ない）
    /// @param position   画面の真ん中からの、四角の真ん中の位置（基準の解像度 1280 × 720 の画素）
    /// @param size       四角の大きさ（基準の解像度の画素）
    /// @param fontSize   字の大きさ（基準の解像度の画素）
    /// @return 足した UiText
    Engine::UiText& AddCenteredText(Engine::GameObject& gameObject, const std::shared_ptr<Engine::Font>& font, const Engine::Vector2& position, const Engine::Vector2& size,
        float fontSize);
} // namespace GameUi
