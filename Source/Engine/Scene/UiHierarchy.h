#pragma once

#include <cstdint>

#include "Engine/Scene/UiLayout.h"

namespace Engine {
    class GameObject;
    struct ViewportInfo;

    /// @brief UI の入れ子（9e4b）で、親をたどって作った四角。
    struct UiResolvedFrame {
        UiRectFrame m_frame;       ///< 画面の画素の角と、基準の解像度の画素での大きさ
        std::uint32_t m_depth = 0; ///< UI の親の数（画面が親なら 0。描く順で、同じ層と層の中の順なら親の後に子を描くのに使う）
        float m_groupAlpha = 1.0f; ///< 自分と UI の親の全部のグループの透明度を掛けた値（色の A に掛ける）
    };

    /// @brief gameObject の Transform の親をたどって、最初に見つかった「動いている UiImage（無ければ UiText）を持つ GameObject」（UI の親）を返す（9e4b）。
    ///        間の UI を持たない GameObject は、まとめるための箱として素通りする。見つからなければ nullptr（画面が親）。
    [[nodiscard]] const GameObject* FindUiParent(const GameObject& gameObject);

    /// @brief 置き方 layout の四角を、UI の親の四角の中に作る（親が無ければ画面の中。TryBuildUiRectFrame と同じ値）。親の四角も、同じく親をたどって作る。
    /// @param gameObject 四角を持つ GameObject（親をたどる元）
    /// @param layout     自分の置き方
    /// @param groupAlpha 自分のグループの透明度（0〜1）
    /// @param viewport   画面の大きさ（EngineServices::GetViewport）
    /// @param settings   Scene の UI の設定（Scene::GetUiCanvasSettings）
    /// @param outFrame   作った四角（false のときは変えない）
    /// @return 作れたら true（自分か、どれかの親の四角を作れなければ false。親の描けない子も描かない）
    [[nodiscard]] bool TryResolveUiFrame(const GameObject& gameObject, const UiRectLayout& layout, float groupAlpha, const ViewportInfo& viewport, const UiCanvasSettings& settings,
        UiResolvedFrame& outFrame);
} // namespace Engine
