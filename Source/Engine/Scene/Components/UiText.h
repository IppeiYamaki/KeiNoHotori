#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "Engine/Render/RenderItem.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Scene/UiLayout.h"
#include "Engine/Scene/UiTextLayout.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Font;

    /// @brief 画面に重ねる字（UI の字）。四角を UiRectLayout で置き、その中に字を行送り、揃え、折り返し、簡単な禁則で並べ、
    ///        字のアトラス（Font）の SDF で描く（縁取りつき）。字は SpriteItem（描き方 DistanceFieldText）として積み、SpritePass が UiImage と同じ並びで描く。
    /// @note  文は UTF-16（PLT-WIN-003）。SetText と SetFont で、文の字を Font のアトラスに入れる（初めての字が多いと、そのフレームが重い）。
    ///        単位は基準の解像度の画素（字の大きさは 1 em、縁取りの太さも同じ）。入れ子（9e4b）は UiImage と同じ（Transform の親をたどった、最初の UI の
    ///        四角を親にする。描く順も UiImage と同じく、層 → 層の中の順 → UI の親の数。グループの透明度は、字と縁取りの A に掛ける）。
    ///        当たりの確かめは持たない（ボタンは UiImage で作る）。
    ///        字の並べ方は毎フレーム作り直す（四角の幅が画面の大きさで変わるため）。
    class UiText final : public Component, public IRenderable {
    public:
        UiText();
        ~UiText() override;

        /// @brief 欄の表（文、字の大きさ、色、縁取り、揃え、行の間隔、折り返し、グループの透明度、置き方の 6 つ、層と層の中の順。インスペクター、コードとしてコピー、保存に使う。
        ///        エンジン化の E1）。
        static void Describe(TypeBuilder<UiText>& t);

        /// @brief 文（UTF-16。改行は \n。PLT-WIN-003）。持ち続けるので値で受ける（CPP-CON-008）。制御文字以外の字を Font のアトラスに入れる。
        void SetText(std::wstring text);
        [[nodiscard]] const std::wstring& GetText() const { return m_text; }

        /// @brief 字体（AssetManager::LoadFont で読んだ物。nullptr なら描かない）。文の字をアトラスに入れる。
        void SetFont(std::shared_ptr<Font> font);
        [[nodiscard]] const std::shared_ptr<Font>& GetFont() const { return m_font; }

        /// @brief 字の大きさ（1 em。基準の解像度の画素。0 より大きく 1024 以下。外はアサートして置かない）。既定 32。
        void SetFontSize(float fontSize);
        [[nodiscard]] float GetFontSize() const { return m_fontSize; }

        /// @brief 字の色（RGBA の各成分が有限で 0〜1。乗算済みでないアルファ）。既定は白。
        void SetColor(const Vector4& color);
        [[nodiscard]] const Vector4& GetColor() const { return m_color; }

        /// @brief 縁取りの色（RGBA の各成分が有限で 0〜1）。既定は黒。A が 0 なら縁取りを描かない。
        void SetOutlineColor(const Vector4& color);
        [[nodiscard]] const Vector4& GetOutlineColor() const { return m_outlineColor; }

        /// @brief 縁取りの太さ（基準の解像度の画素。有限で 0 以上。0 で縁取りなし）。既定 0。
        /// @note  描くときの上限は、Font のアトラスの (広がり − 1) ÷ 1 em の画素 × 字の大きさ（既定のアトラスで字の大きさの 5/48）。越えたら上限で描く。
        void SetOutlineWidth(float width);
        [[nodiscard]] float GetOutlineWidth() const { return m_outlineWidth; }

        void SetHorizontalAlignment(UiTextHorizontalAlignment alignment) { m_horizontalAlignment = alignment; }
        [[nodiscard]] UiTextHorizontalAlignment GetHorizontalAlignment() const { return m_horizontalAlignment; }
        void SetVerticalAlignment(UiTextVerticalAlignment alignment) { m_verticalAlignment = alignment; }
        [[nodiscard]] UiTextVerticalAlignment GetVerticalAlignment() const { return m_verticalAlignment; }

        /// @brief 行の間隔の倍率（字体の行の高さに掛ける。有限で 0 より大きい）。既定 1。
        void SetLineSpacing(float lineSpacing);
        [[nodiscard]] float GetLineSpacing() const { return m_lineSpacing; }

        /// @brief 四角の幅で折り返すか（false なら、改行の所だけで行を変える）。既定 true。
        void SetWrapEnabled(bool isWrapEnabled) { m_isWrapEnabled = isWrapEnabled; }
        [[nodiscard]] bool IsWrapEnabled() const { return m_isWrapEnabled; }

        /// @brief 置き方（UiImage と同じ。使えない値はアサートして置かない）。
        void SetLayout(const UiRectLayout& layout);
        [[nodiscard]] const UiRectLayout& GetLayout() const { return m_layout; }
        void SetAnchors(const Vector2& anchorMin, const Vector2& anchorMax);
        [[nodiscard]] const Vector2& GetAnchorMin() const { return m_layout.m_anchorMin; }
        [[nodiscard]] const Vector2& GetAnchorMax() const { return m_layout.m_anchorMax; }
        void SetPivot(const Vector2& pivot);
        [[nodiscard]] const Vector2& GetPivot() const { return m_layout.m_pivot; }
        void SetAnchoredPosition(const Vector2& anchoredPosition);
        [[nodiscard]] const Vector2& GetAnchoredPosition() const { return m_layout.m_anchoredPosition; }
        void SetSizeDelta(const Vector2& sizeDelta);
        [[nodiscard]] const Vector2& GetSizeDelta() const { return m_layout.m_sizeDelta; }
        void SetRotation(float radians);
        [[nodiscard]] float GetRotation() const { return m_layout.m_rotation; }

        void SetLayer(RenderLayer layer) { m_layer = layer; }
        [[nodiscard]] RenderLayer GetLayer() const { return m_layer; }
        void SetOrderInLayer(std::uint16_t orderInLayer) { m_orderInLayer = orderInLayer; }
        [[nodiscard]] std::uint16_t GetOrderInLayer() const { return m_orderInLayer; }

        /// @brief グループの透明度（有限で 0〜1。既定 1）。自分と子孫（UI の入れ子の子）の色の A に掛ける（UiImage と同じ。9e4b）。
        void SetGroupAlpha(float alpha);
        [[nodiscard]] float GetGroupAlpha() const { return m_groupAlpha; }

        /// @brief 縁取りの、描くときに効く太さ（基準の解像度の画素。上限で抑えた値。縁取りの色の A が 0 か、フォントが無ければ 0）。
        [[nodiscard]] float ComputeEffectiveOutlineWidth() const;

        /// @brief 字を並べ、画素を持つ字ごとに SpriteItem を積む（縁取りが効くときは、全部の字の縁取りを先に、字の中を後に積む）。
        void Submit(RenderQueue& queue) const override;

#if ENGINE_DEBUG_TOOLS
        /// @brief フォントの名前と字の数と、親の四角（UI の親の名前か「画面」。9e4b の入れ子。出すだけ）を出す（フォントは資産の欄（E2）なので表に無い。値の欄は欄の表 Describe が出す。エンジン化の E1）。
        void OnDebugGui(IDebugGui& gui) override;
#endif

    private:
        /// @brief 文の字（制御文字を除く）を Font のアトラスに入れる（SetText と SetFont が呼ぶ）。
        void EnsureGlyphs();

        std::wstring m_text;
        std::u32string m_codepoints; ///< m_text の字の番号（SetText で作る）
        std::shared_ptr<Font> m_font;
        float m_fontSize = 32.0f;
        Vector4 m_color = { 1.0f, 1.0f, 1.0f, 1.0f };
        Vector4 m_outlineColor = { 0.0f, 0.0f, 0.0f, 1.0f };
        float m_outlineWidth = 0.0f;
        UiTextHorizontalAlignment m_horizontalAlignment = UiTextHorizontalAlignment::Left;
        UiTextVerticalAlignment m_verticalAlignment = UiTextVerticalAlignment::Top;
        float m_lineSpacing = 1.0f;
        bool m_isWrapEnabled = true;
        UiRectLayout m_layout;
        RenderLayer m_layer = RenderLayer::Default;
        std::uint16_t m_orderInLayer = 0;
        float m_groupAlpha = 1.0f; ///< 自分と子孫の色の A に掛ける（9e4b）
    };
} // namespace Engine
