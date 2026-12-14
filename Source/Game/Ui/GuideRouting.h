#pragma once

#include <optional>
#include <string_view>

#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

/// @brief 案内の字の、出す所の振り分けに使う今の状態（RiverScene が毎フレーム各 Component から集める）。
struct GuideInputs final {
    std::wstring_view m_rest;      ///< 椅子・テントの案内（CampRest。座っている間は早送りと立つ案内）
    std::optional<Engine::Vector3> m_restAnchor; ///< 椅子・テントの案内を出す世界の点（S5b。無ければ画面の下の真ん中）
    bool m_isSleeping = false;     ///< テントで眠っている
    bool m_isSeated = false;       ///< 椅子に座っている
    std::wstring_view m_cooking;   ///< たき火で焼く・食べる案内（FishCooking）
    std::optional<Engine::Vector3> m_cookingAnchor; ///< たき火の案内を出す世界の点（S5b。無ければ画面の下の真ん中）
    bool m_isJournalOpen = false;  ///< 手帳を開いている
    std::wstring_view m_items;     ///< 持ち物の案内（HandItems。竿・懐中電灯・持ち物のリング）
};

/// @brief 振り分けた案内の字（空なら出さない）。
struct GuideTexts final {
    std::wstring_view m_center; ///< 画面の下の真ん中（物の所の案内のうち、物の所の点が無い物）
    std::wstring_view m_world;  ///< 物の所の 3D の字（椅子に座る・テントで眠る・焼く・食べる。S5b）
    Engine::Vector3 m_worldAnchor; ///< m_world を出す世界の点（m_world が空なら使わない）
    std::wstring_view m_edge;   ///< 画面の左下の端（持ち物と早送りの案内。小さい字）
};

/// @brief 案内の字を、画面の下の真ん中と左下の端に振り分ける決まり（D3D12 にも Scene にも触れない CPU の値。見た目の計画 plan_settings_look.md の S5a）。
/// @note  ユーザーの言葉「持ち物系はどっか端っこ（画面の右上とか左下とか）とかに書いといてください」。端は左下（手に持つ物が画面の右下に出るので、重ならない左）。
///        物の所の案内は、物の所の点があれば FW12 の WorldText で物の所に出し（S5b）、無ければ画面の下の真ん中に出す。
namespace GuideRouting {
    /// @brief 左下の端の字の、画面の左下の角からの余白と、四角の大きさと、字の大きさ（基準の解像度 1280 × 720 の画素。2 行まで折り返す）。
    inline constexpr Engine::Vector2 kEdgeMargin(24.0f, 20.0f);
    inline constexpr Engine::Vector2 kEdgeSize(600.0f, 52.0f);
    inline constexpr float kEdgeFontSize = 18.0f;
    /// @brief 物の所の 3D の字の大きさ（画面で一定。基準の解像度 1280 × 720 の画素）と、薄い背景の色（S5b。計画の 6 節「16〜18 px、薄い背景」）。
    inline constexpr float kWorldFontSize = 17.0f;
    inline constexpr Engine::Vector4 kWorldBackground(0.0f, 0.0f, 0.0f, 0.35f);

    /// @brief 物の所の案内を、点があれば物の所の 3D の字に、無ければ画面の下の真ん中に入れる（Decide が使う）。
    /// @param texts  入れる先
    /// @param text   案内の字
    /// @param anchor 物の所の点
    inline void PlaceObjectGuide(GuideTexts& texts, std::wstring_view text, const std::optional<Engine::Vector3>& anchor) {
        if (anchor.has_value() && !text.empty()) {
            texts.m_world = text;
            texts.m_worldAnchor = *anchor;
            return;
        }
        texts.m_center = text;
    }

    /// @brief 今の状態から、どの案内をどこに出すかを決める。
    /// @param inputs 今の状態
    /// @return 振り分けた字（inputs の文を指す。inputs の文より長く持たない）
    /// @note  物の所: 眠る・椅子とテントの案内を先に、無ければたき火の案内（今までの 1 行と同じ順）。点があれば 3D の字、無ければ画面の下の真ん中。
    ///        端: 座っている間は早送りと立つ案内。ほかは持ち物の案内（手帳を開いている間と眠っている間は出さない）。
    ///        今までは、たき火の案内が出ている間は持ち物の案内を出さなかったが、出す所が分かれたので両方出す。
    [[nodiscard]] inline GuideTexts Decide(const GuideInputs& inputs) {
        GuideTexts texts;
        const bool hasRest = inputs.m_isSleeping || !inputs.m_rest.empty();
        if (hasRest && inputs.m_isSeated && !inputs.m_isSleeping) {
            texts.m_edge = inputs.m_rest;
        }
        else if (hasRest) {
            PlaceObjectGuide(texts, inputs.m_rest, inputs.m_restAnchor);
        }
        else {
            PlaceObjectGuide(texts, inputs.m_cooking, inputs.m_cookingAnchor);
        }
        if (texts.m_edge.empty() && !inputs.m_isSeated && !inputs.m_isSleeping && !inputs.m_isJournalOpen) {
            texts.m_edge = inputs.m_items;
        }
        return texts;
    }
} // namespace GuideRouting
