#pragma once

#include <memory>
#include <string>
#include <vector>

#include "Engine/Render/WorldTextItem.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Scene/UiTextLayout.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Font;

    /// @brief 3D 空間の 1 点（GameObject の Transform の世界の位置）に、カメラに正面を向けて出す字（案内の字や看板）。字は UiText と同じ Font の SDF で描き
    ///        （縁取りつき）、並べ方（行送り、横の揃え、折り返し、禁則）も UiText と同じ（UiTextLayout）。WorldTextItem として積み、WorldTextPass が視点ごとに
    ///        画面に平行な四角にして、ポストエフェクトの後に描く（光らず、夜でも昼でも同じ色）。
    /// @note  文は UTF-16（PLT-WIN-003）。SetText と SetFont で、文の字を Font のアトラスに入れる（UiText と同じ）。
    ///        大きさは 2 つの形: 画面で一定（字の大きさの単位は基準の解像度の画素。UI と同じ倍率で、近くても遠くても画面で同じ大きさ）と、世界の大きさ（単位は m）。
    ///        字の塊の中の点の位置はピボット（(0, 0) が左上、(1, 1) が右下。既定は真ん中）。物の陰に隠れる（既定）か、隠さないかを選べる。
    ///        地の板（字の塊の後ろの色の四角。A が 0 なら描かない）と、遠さで消す距離を持つ。光は受けない。層と UI の入れ子は持たない（遠い順に描く）。
    ///        当たりの確かめは持たない。字の並べ方は毎フレーム作り直す（UiText と同じ）。
    class WorldText final : public Component, public IRenderable {
    public:
        WorldText();
        ~WorldText() override;

        /// @brief 欄の表（文、字の大きさ、大きさの形、色、縁取り、揃え、行の間隔、折り返しの幅、ピボット、物の陰、深度のずらし、地の板、遠さで消す距離。
        ///        インスペクター、コードとしてコピー、保存に使う）。
        static void Describe(TypeBuilder<WorldText>& t);

        /// @brief 文（UTF-16。改行は \n。PLT-WIN-003）。持ち続けるので値で受ける（CPP-CON-008）。制御文字以外の字を Font のアトラスに入れる。
        void SetText(std::wstring text);
        [[nodiscard]] const std::wstring& GetText() const { return m_text; }

        /// @brief 字体（AssetManager::LoadFont で読んだ物。nullptr なら描かない）。文の字をアトラスに入れる。
        void SetFont(std::shared_ptr<Font> font);
        [[nodiscard]] const std::shared_ptr<Font>& GetFont() const { return m_font; }

        /// @brief 大きさの形（画面で一定か、世界の大きさか）。既定は画面で一定。字の大きさ、縁取りの太さ、折り返しの幅、地の板の余白の単位が、この形で変わる。
        void SetSizeMode(WorldTextSizeMode sizeMode) { m_sizeMode = sizeMode; }
        [[nodiscard]] WorldTextSizeMode GetSizeMode() const { return m_sizeMode; }

        /// @brief 字の大きさ（1 em。画面で一定なら基準の解像度の画素、世界の大きさなら m。有限で 0 より大きく 1024 以下。外はアサートして置かない）。既定 24。
        void SetFontSize(float fontSize);
        [[nodiscard]] float GetFontSize() const { return m_fontSize; }

        /// @brief 字の色（RGBA の各成分が有限で 0〜1。乗算済みでないアルファ）。既定は白。
        void SetColor(const Vector4& color);
        [[nodiscard]] const Vector4& GetColor() const { return m_color; }

        /// @brief 縁取りの色（RGBA の各成分が有限で 0〜1）。既定は黒。A が 0 なら縁取りを描かない。
        void SetOutlineColor(const Vector4& color);
        [[nodiscard]] const Vector4& GetOutlineColor() const { return m_outlineColor; }

        /// @brief 縁取りの太さ（字の大きさと同じ単位。有限で 0 以上。0 で縁取りなし）。既定 0。描くときの上限は UiText と同じ（字の大きさの 5/48 ほど）。
        void SetOutlineWidth(float width);
        [[nodiscard]] float GetOutlineWidth() const { return m_outlineWidth; }

        void SetHorizontalAlignment(UiTextHorizontalAlignment alignment) { m_horizontalAlignment = alignment; }
        [[nodiscard]] UiTextHorizontalAlignment GetHorizontalAlignment() const { return m_horizontalAlignment; }

        /// @brief 行の間隔の倍率（字体の行の高さに掛ける。有限で 0 より大きい）。既定 1。
        void SetLineSpacing(float lineSpacing);
        [[nodiscard]] float GetLineSpacing() const { return m_lineSpacing; }

        /// @brief 折り返しの幅（字の大きさと同じ単位。有限で 0 以上。0 なら改行の所だけで行を変える）。既定 0。
        void SetMaxWidth(float maxWidth);
        [[nodiscard]] float GetMaxWidth() const { return m_maxWidth; }

        /// @brief 字の塊の中の、点（Transform の位置）に合わせる所（(0, 0) が左上、(1, 1) が右下。各成分が有限）。既定 (0.5, 0.5) の真ん中。下の真ん中は (0.5, 1)。
        void SetPivot(const Vector2& pivot);
        [[nodiscard]] const Vector2& GetPivot() const { return m_pivot; }

        /// @brief 場面の物の陰に隠れるか（false なら、いつも物の上に描く。暗い所や細い物の向こう）。既定 true。
        void SetOccluded(bool isOccluded) { m_isOccluded = isOccluded; }
        [[nodiscard]] bool IsOccluded() const { return m_isOccluded; }

        /// @brief 物の陰を比べる深さを、カメラの方へ寄せる量（m。有限で 0 以上。字が物に少しめり込む所で欠けないように）。既定 0.05。
        void SetDepthBias(float depthBias);
        [[nodiscard]] float GetDepthBias() const { return m_depthBias; }

        /// @brief 地の板の色（RGBA の各成分が有限で 0〜1。A が 0 なら描かない）。既定は A 0。
        void SetBackgroundColor(const Vector4& color);
        [[nodiscard]] const Vector4& GetBackgroundColor() const { return m_backgroundColor; }

        /// @brief 地の板の余白（字の塊の四角の外へ広げる幅。字の大きさと同じ単位。有限で 0 以上）。既定 6。
        void SetBackgroundPadding(float padding);
        [[nodiscard]] float GetBackgroundPadding() const { return m_backgroundPadding; }

        /// @brief 遠さで消す始まりの距離（m。有限で 0 以上）。カメラから点までの距離がここ以下なら A を掛けない。既定 0。
        void SetFadeStartDistance(float distance);
        [[nodiscard]] float GetFadeStartDistance() const { return m_fadeStartDistance; }

        /// @brief 遠さで消す終わりの距離（m。有限で 0 以上。0 なら遠さで消さない）。ここで A が 0 になり、始まりとの間は線形（ComputeWorldTextFadeAlpha）。既定 0。
        void SetFadeEndDistance(float distance);
        [[nodiscard]] float GetFadeEndDistance() const { return m_fadeEndDistance; }

        /// @brief 縁取りの、描くときに効く太さ（字の大きさと同じ単位。上限で抑えた値。縁取りの色の A が 0 か、フォントが無ければ 0）。
        [[nodiscard]] float ComputeEffectiveOutlineWidth() const;

        /// @brief 字を並べ、塊の四角（字の単位。点からのずれ）を作って、WorldTextItem として積む（板 → 縁取り → 字の中の順）。
        void Submit(RenderQueue& queue) const override;

        /// @brief 字を並べた四角を作る（Submit が使う。Tests12 が UiText と並べ方が同じことを見る口）。字の単位で、点からのずれ（x は右、y は下）。
        /// @return 板（A が 0 より大きいとき）→ 縁取り（効くとき）→ 字の中の順の四角。フォントか文が無ければ空
        [[nodiscard]] std::vector<WorldTextGlyph> BuildGlyphs() const;

#if ENGINE_DEBUG_TOOLS
        /// @brief フォントの名前と字の数を出す（値の欄は欄の表 Describe が出す）。
        void OnDebugGui(IDebugGui& gui) override;
#endif

    private:
        /// @brief 文の字（制御文字を除く）を Font のアトラスに入れる（SetText と SetFont が呼ぶ）。
        void EnsureGlyphs();

        std::wstring m_text;
        std::u32string m_codepoints; ///< m_text の字の番号（SetText で作る）
        std::shared_ptr<Font> m_font;
        WorldTextSizeMode m_sizeMode = WorldTextSizeMode::ScreenConstant;
        float m_fontSize = 24.0f;
        Vector4 m_color = { 1.0f, 1.0f, 1.0f, 1.0f };
        Vector4 m_outlineColor = { 0.0f, 0.0f, 0.0f, 1.0f };
        float m_outlineWidth = 0.0f;
        UiTextHorizontalAlignment m_horizontalAlignment = UiTextHorizontalAlignment::Center;
        float m_lineSpacing = 1.0f;
        float m_maxWidth = 0.0f;
        Vector2 m_pivot = { 0.5f, 0.5f };
        bool m_isOccluded = true;
        float m_depthBias = 0.05f;
        Vector4 m_backgroundColor = { 0.0f, 0.0f, 0.0f, 0.0f };
        float m_backgroundPadding = 6.0f;
        float m_fadeStartDistance = 0.0f;
        float m_fadeEndDistance = 0.0f;
    };
} // namespace Engine
