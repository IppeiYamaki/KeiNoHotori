#include "Engine/Scene/Components/UiText.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

#include "Engine/Graphics/Font.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Render/SpriteItem.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/UiHierarchy.h"
#include "Engine/Scene/ViewportInfo.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/StringConvert.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

#if ENGINE_DEBUG_TOOLS
#include <format>
#include <string>

#include "Engine/Scene/DebugCode.h"
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace {
    /// @brief インスペクターの欄の範囲と速さ（字の大きさと縁取り、置き方の位置と大きさは基準の解像度の画素、アンカーとピボットは割合。置き方の速さは UiImage と同じ）。
    constexpr float kFontSizeDragSpeed = 0.5f;
    constexpr float kMinFontSizeField = 1.0f;
    constexpr float kOutlineDragSpeed = 0.05f;
    constexpr float kMaxOutlineField = 64.0f;
    constexpr float kLineSpacingDragSpeed = 0.01f;
    constexpr float kMinLineSpacingField = 0.1f;
    constexpr float kMaxLineSpacingField = 4.0f;
    constexpr float kAnchorDragSpeed = 0.005f;
    constexpr float kPivotDragSpeed = 0.005f;
    constexpr float kPositionDragSpeed = 1.0f;
    constexpr float kSizeDragSpeed = 1.0f;
    /// グループの透明度の欄（9e4b の入れ子）
    constexpr float kGroupAlphaDragSpeed = 0.01f;
} // namespace

namespace Engine {
    namespace {
        /// 字の大きさの上限（基準の解像度の画素で 1 em）
        constexpr float kMaxFontSize = 1024.0f;

        /// @brief 有限で、0〜1 に入るか。
        [[nodiscard]] bool IsFiniteInUnitRange(float value) { return std::isfinite(value) && value >= 0.0f && value <= 1.0f; }

        /// @brief 色の各成分が有限で 0〜1 か。
        [[nodiscard]] bool IsUsableColor(const Vector4& color) {
            return IsFiniteInUnitRange(color.x) && IsFiniteInUnitRange(color.y) && IsFiniteInUnitRange(color.z) && IsFiniteInUnitRange(color.w);
        }

        /// @brief 改行とタブなどの制御文字か（アトラスに入れない）。
        [[nodiscard]] bool IsControlCharacter(char32_t codepoint) { return codepoint < 0x20 || codepoint == 0x7F; }
    } // namespace

    UiText::UiText() = default;

    UiText::~UiText() = default;

    void UiText::SetText(std::wstring text) {
        m_text = std::move(text);
        m_codepoints = DecodeUtf16(m_text);
        EnsureGlyphs();
    }

    void UiText::SetFont(std::shared_ptr<Font> font) {
        m_font = std::move(font);
        EnsureGlyphs();
    }

    void UiText::SetFontSize(float fontSize) {
        const bool isUsable = std::isfinite(fontSize) && fontSize > 0.0f && fontSize <= kMaxFontSize;
        ENGINE_ASSERT(isUsable, "A UI text font size must be greater than 0 and at most 1024.");
        if (!isUsable) {
            return;
        }
        m_fontSize = fontSize;
    }

    void UiText::SetColor(const Vector4& color) {
        const bool isUsable = IsUsableColor(color);
        ENGINE_ASSERT(isUsable, "A UI text color must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_color = color;
    }

    void UiText::SetGroupAlpha(float alpha) {
        const bool isUsable = IsFiniteInUnitRange(alpha);
        ENGINE_ASSERT(isUsable, "A UI text group alpha must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_groupAlpha = alpha;
    }

    void UiText::SetOutlineColor(const Vector4& color) {
        const bool isUsable = IsUsableColor(color);
        ENGINE_ASSERT(isUsable, "A UI text outline color must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_outlineColor = color;
    }

    void UiText::SetOutlineWidth(float width) {
        const bool isUsable = std::isfinite(width) && width >= 0.0f;
        ENGINE_ASSERT(isUsable, "A UI text outline width must be finite and 0 or more.");
        if (!isUsable) {
            return;
        }
        m_outlineWidth = width;
    }

    void UiText::SetLineSpacing(float lineSpacing) {
        const bool isUsable = std::isfinite(lineSpacing) && lineSpacing > 0.0f;
        ENGINE_ASSERT(isUsable, "A UI text line spacing must be finite and greater than 0.");
        if (!isUsable) {
            return;
        }
        m_lineSpacing = lineSpacing;
    }

    void UiText::SetLayout(const UiRectLayout& layout) {
        const bool isUsable = IsValidUiRectLayout(layout);
        ENGINE_ASSERT(isUsable, "A UI text layout needs anchors within [0, 1] with min <= max and finite values.");
        if (!isUsable) {
            return;
        }
        m_layout = layout;
    }

    void UiText::SetAnchors(const Vector2& anchorMin, const Vector2& anchorMax) {
        UiRectLayout layout = m_layout;
        layout.m_anchorMin = anchorMin;
        layout.m_anchorMax = anchorMax;
        SetLayout(layout);
    }

    void UiText::SetPivot(const Vector2& pivot) {
        UiRectLayout layout = m_layout;
        layout.m_pivot = pivot;
        SetLayout(layout);
    }

    void UiText::SetAnchoredPosition(const Vector2& anchoredPosition) {
        UiRectLayout layout = m_layout;
        layout.m_anchoredPosition = anchoredPosition;
        SetLayout(layout);
    }

    void UiText::SetSizeDelta(const Vector2& sizeDelta) {
        UiRectLayout layout = m_layout;
        layout.m_sizeDelta = sizeDelta;
        SetLayout(layout);
    }

    void UiText::SetRotation(float radians) {
        UiRectLayout layout = m_layout;
        layout.m_rotation = radians;
        SetLayout(layout);
    }

    float UiText::ComputeEffectiveOutlineWidth() const {
        if (m_font == nullptr || !(m_outlineColor.w > 0.0f) || !(m_outlineWidth > 0.0f)) {
            return 0.0f;
        }
        // SDF は縁から広がりの分までしか距離を持たないので、滑らかにする 1 画素を残した所までにする（アトラスの画素を、字の大きさの単位に直す）
        const FontAtlasSettings& atlas = m_font->GetAtlasSettings();
        const float maxWidth = static_cast<float>(atlas.m_spreadPixels - 1) / static_cast<float>(atlas.m_emPixels) * m_fontSize;
        return std::min(m_outlineWidth, maxWidth);
    }

    void UiText::Submit(RenderQueue& queue) const {
        if (m_font == nullptr || m_codepoints.empty()) {
            return;
        }
        const float outlineWidth = ComputeEffectiveOutlineWidth();
        // 四角は、UI の親をたどって作る（9e4b の入れ子。親が無ければ画面の中で、前と同じ値）
        UiResolvedFrame resolved;
        if (!TryResolveUiFrame(GetGameObject(), m_layout, m_groupAlpha, GetServices().GetViewport(), GetScene().GetUiCanvasSettings(), resolved)) {
            return;
        }
        const UiRectFrame& frame = resolved.m_frame;
        // グループの透明度（自分と UI の親の全部）が 0 なら、字も縁取りも見えないので積まない
        if (!(resolved.m_groupAlpha > 0.0f)) {
            return;
        }
        // グループの透明度を、字と縁取りの A に掛ける（1 なら前と同じ値。縁取りの有る無しは前と同じく太さで決める）
        const Vector4 color(m_color.x, m_color.y, m_color.z, m_color.w * resolved.m_groupAlpha);
        const Vector4 outlineColorWithGroup(m_outlineColor.x, m_outlineColor.y, m_outlineColor.z, m_outlineColor.w * resolved.m_groupAlpha);
        const bool hasOutline = outlineWidth > 0.0f;
        // 字も縁取りも見えないなら積まない（NaN はセッターが置かないが、比べの形で断る）
        if (!(color.w > 0.0f) && !hasOutline) {
            return;
        }
        const std::uint8_t hierarchyDepth = static_cast<std::uint8_t>(resolved.m_depth < 255 ? resolved.m_depth : 255);
        // 字ごとの送りの幅（アトラスに無い字は 0。制御文字は並べ方が飛ばす）
        std::vector<float> advances(m_codepoints.size(), 0.0f);
        for (std::size_t index = 0; index < m_codepoints.size(); ++index) {
            if (const GlyphInfo* const glyph = m_font->FindGlyph(m_codepoints[index])) {
                advances[index] = glyph->m_advance;
            }
        }
        UiTextStyle style;
        style.m_fontSize = m_fontSize;
        style.m_lineSpacing = m_lineSpacing;
        style.m_horizontalAlignment = m_horizontalAlignment;
        style.m_verticalAlignment = m_verticalAlignment;
        style.m_isWrapEnabled = m_isWrapEnabled;
        const UiTextLayoutResult layout = LayoutUiText(m_codepoints, advances, m_font->GetLineMetrics(), style, frame.m_size);

        // 縁取りの外の縁の SDF の値（縁が 0.5。広がりの分で 0 になる）
        const FontAtlasSettings& atlas = m_font->GetAtlasSettings();
        const float outlineEdge = 0.5f - outlineWidth * static_cast<float>(atlas.m_emPixels) / m_fontSize / (2.0f * static_cast<float>(atlas.m_spreadPixels));
        const auto submitGlyphs = [&](const Vector4& glyphColor, const Vector4& outlineColor, float overlayFillAlpha) {
            for (const UiTextGlyphPlacement& placement : layout.m_glyphs) {
                const GlyphInfo* const glyph = m_font->FindGlyph(m_codepoints[placement.m_index]);
                if (glyph == nullptr || !glyph->m_hasImage) {
                    continue;
                }
                // 字の四角（基準線の原点から、1 em に対する割合）を、四角の左上が原点の単位（基準の解像度の画素。y は下）にしてから画面の画素にする
                const float left = placement.m_origin.x + glyph->m_planeRect.x * m_fontSize;
                const float top = placement.m_origin.y + glyph->m_planeRect.y * m_fontSize;
                const float right = left + glyph->m_planeRect.z * m_fontSize;
                const float bottom = top + glyph->m_planeRect.w * m_fontSize;
                SpriteItem item;
                item.m_corners = { MapUiRectPoint(frame, Vector2(left, top)), MapUiRectPoint(frame, Vector2(right, top)), MapUiRectPoint(frame, Vector2(left, bottom)),
                    MapUiRectPoint(frame, Vector2(right, bottom)) };
                item.m_uvRect = glyph->m_uvRect;
                item.m_color = glyphColor;
                item.m_texture = m_font->GetPageTexture(glyph->m_page);
                item.m_layer = m_layer;
                item.m_orderInLayer = m_orderInLayer;
                item.m_hierarchyDepth = hierarchyDepth;
                item.m_shading = SpriteShading::DistanceFieldText;
                item.m_outlineColor = outlineColor;
                item.m_outlineEdge = outlineEdge;
                item.m_overlayFillAlpha = overlayFillAlpha;
                queue.SubmitSprite(item);
            }
        };
        const Vector4 noColor(0.0f, 0.0f, 0.0f, 0.0f);
        if (hasOutline) {
            // 縁取りを先に全部、字の中を後に積む（隣の字の縁取りが、前の字の中に重ならない。字ごとに四角を 2 枚積むが、同じページの字なら、2 つの回の四角はテクスチャも描き方も同じなので、SpritePass が積んだ順のまま 1 回の DrawInstanced で描く）
            // 縁取りの回には、後で上に重ねる字の A を渡す（SpriteTextPS が輪の A を補い、重ねた結果を 1 回で描く式と同じにする）
            submitGlyphs(Vector4(color.x, color.y, color.z, 0.0f), outlineColorWithGroup, color.w);
            submitGlyphs(color, noColor, 0.0f);
        }
        else {
            submitGlyphs(color, noColor, 0.0f);
        }
    }

    void UiText::EnsureGlyphs() {
        if (m_font == nullptr || m_codepoints.empty()) {
            return;
        }
        std::u32string printable;
        printable.reserve(m_codepoints.size());
        std::copy_if(m_codepoints.begin(), m_codepoints.end(), std::back_inserter(printable), [](char32_t codepoint) { return !IsControlCharacter(codepoint); });
        (void)m_font->EnsureGlyphs(printable);
    }

    void UiText::Describe(TypeBuilder<UiText>& t) {
        // フォント（資産の欄。ファイルにはファミリーの名前と太さで書く。エンジン化の E2 ②）。文より先に入れる（字をアトラスに入れ直さないように）
        ENGINE_PROPERTY(t, "font", GetFont, SetFont).Label("フォント", "Font");
        // 文の欄は、打ち終えたとき（欄を離れたとき）だけ入れる（SetText は字をアトラスに入れるので重い。FieldInspector）
        ENGINE_PROPERTY(t, "text", GetText, SetText).Label("文", "Text");
        ENGINE_PROPERTY(t, "fontSize", GetFontSize, SetFontSize).Label("字の大きさ", "Font size").Speed(kFontSizeDragSpeed).DragRange(kMinFontSizeField, kMaxFontSize).MinExclusive(0.0).Max(kMaxFontSize);
        // 色は RGBA の各成分を 0〜1 に収める（セッターの範囲と同じ。A も同じ欄で直す）
        ENGINE_PROPERTY(t, "color", GetColor, SetColor).Label("色", "Color").Color().Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "outlineColor", GetOutlineColor, SetOutlineColor).Label("縁取りの色", "Outline color").Color().Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "outlineWidth", GetOutlineWidth, SetOutlineWidth).Label("縁取りの太さ", "Outline width").Speed(kOutlineDragSpeed).DragRange(0.0, kMaxOutlineField).Min(0.0);
        ENGINE_PROPERTY(t, "horizontalAlignment", GetHorizontalAlignment, SetHorizontalAlignment)
            .Label("横の揃え", "Horizontal alignment")
            .Enum({ EnumItem(UiTextHorizontalAlignment::Left, "Left", "Left", "Left"), EnumItem(UiTextHorizontalAlignment::Center, "Center", "Center", "Center"),
                EnumItem(UiTextHorizontalAlignment::Right, "Right", "Right", "Right") });
        ENGINE_PROPERTY(t, "verticalAlignment", GetVerticalAlignment, SetVerticalAlignment)
            .Label("縦の揃え", "Vertical alignment")
            .Enum({ EnumItem(UiTextVerticalAlignment::Top, "Top", "Top", "Top"), EnumItem(UiTextVerticalAlignment::Middle, "Middle", "Middle", "Middle"),
                EnumItem(UiTextVerticalAlignment::Bottom, "Bottom", "Bottom", "Bottom") });
        ENGINE_PROPERTY(t, "lineSpacing", GetLineSpacing, SetLineSpacing)
            .Label("行の間隔", "Line spacing")
            .Speed(kLineSpacingDragSpeed)
            .DragRange(kMinLineSpacingField, kMaxLineSpacingField).MinExclusive(0.0);
        ENGINE_PROPERTY(t, "wrap", IsWrapEnabled, SetWrapEnabled).Label("折り返し", "Wrap");
        // グループの透明度（9e4b の入れ子）: 字と縁取りの A に掛ける（UI の子孫にも掛かる）
        ENGINE_PROPERTY(t, "groupAlpha", GetGroupAlpha, SetGroupAlpha)
            .Label("グループの透明度", "Group alpha")
            .Tooltip("字と縁取りと、UI の子孫の色の A に掛ける", "Multiplies the alpha of the text, its outline and its UI descendants")
            .Speed(kGroupAlphaDragSpeed)
            .Range(0.0, 1.0);
        // 置き方（UiImage と同じ 6 つの欄）。アンカーの最小と最大は 2 つ組のセッターに片方ずつ入れ、最小を最大より大きくしたら最大を、最大を最小より
        // 小さくしたら最小を一緒に動かす（読み込みの途中でも最小 ≤ 最大を崩さず、SetLayout のアサートに当たらないように）
        t.Property("anchorMin", &UiText::GetAnchorMin,
             [](UiText& text, const Vector2& anchorMin) {
                 const Vector2& anchorMax = text.GetAnchorMax();
                 text.SetAnchors(anchorMin, Vector2(std::max(anchorMax.x, anchorMin.x), std::max(anchorMax.y, anchorMin.y)));
             })
            .Label("アンカーの最小", "Anchor min")
            .Speed(kAnchorDragSpeed)
            .Range(0.0, 1.0)
            .Code("SetAnchors({anchorMin}, {anchorMax})");
        t.Property("anchorMax", &UiText::GetAnchorMax,
             [](UiText& text, const Vector2& anchorMax) {
                 const Vector2& anchorMin = text.GetAnchorMin();
                 text.SetAnchors(Vector2(std::min(anchorMin.x, anchorMax.x), std::min(anchorMin.y, anchorMax.y)), anchorMax);
             })
            .Label("アンカーの最大", "Anchor max")
            .Speed(kAnchorDragSpeed)
            .Range(0.0, 1.0)
            .Code("SetAnchors({anchorMin}, {anchorMax})");
        ENGINE_PROPERTY(t, "pivot", GetPivot, SetPivot).Label("ピボット", "Pivot").Speed(kPivotDragSpeed);
        ENGINE_PROPERTY(t, "anchoredPosition", GetAnchoredPosition, SetAnchoredPosition).Label("位置", "Position").Speed(kPositionDragSpeed);
        ENGINE_PROPERTY(t, "sizeDelta", GetSizeDelta, SetSizeDelta).Label("大きさ", "Size").Speed(kSizeDragSpeed);
        ENGINE_PROPERTY(t, "rotation", GetRotation, SetRotation).Label("回転", "Rotation").Angle();
        // 描画の層はどの数も並べの鍵として正しい（0 背景、100 既定、200 前景。ScreenFade は 255）ので、列挙の項目でなく 0〜255 の整数の欄にする
        t.Property("layer", [](const UiText& c) { return static_cast<std::uint8_t>(c.GetLayer()); }, [](UiText& c, std::uint8_t layer) { c.SetLayer(static_cast<RenderLayer>(layer)); })
            .Label("層", "Layer")
            .Tooltip("小さい層から描く（0 背景、100 既定、200 前景）", "Drawn from the smallest layer (0 background, 100 default, 200 foreground)")
            .Code("SetLayer(static_cast<Engine::RenderLayer>({layer}))");
        ENGINE_PROPERTY(t, "orderInLayer", GetOrderInLayer, SetOrderInLayer).Label("層の中の順", "Order in layer");
    }

#if ENGINE_DEBUG_TOOLS
    void UiText::OnDebugGui(IDebugGui& gui) {
        // 値の欄は欄の表（Describe）が出す。ここはフォント（資産。E2）と、親の四角（計算で決まる。9e4b）だけ
        const DebugLanguage language = gui.GetLanguage();
        if (m_font != nullptr) {
            const std::string family = WideToUtf8(m_font->GetFamilyName());
            const bool isBold = m_font->GetWeight() == FontWeight::Bold;
            const std::string text = language == DebugLanguage::Japanese
                ? std::format("フォント: {}（{}）、字 {}、アトラス {} 枚", family, isBold ? "太字" : "標準", m_font->GetGlyphCount(), m_font->GetPageCount())
                : std::format("Font: {} ({}), glyphs {}, atlas pages {}", family, isBold ? "bold" : "normal", m_font->GetGlyphCount(), m_font->GetPageCount());
            gui.ShowText(text.c_str());
        }
        else {
            gui.ShowText(SelectDebugText(language, "フォント: なし（描かない）", "Font: none (not drawn)"));
        }
        // 親の四角（9e4b の入れ子。UI の親の GameObject の名前か、画面）
        const GameObject* parent = FindUiParent(GetGameObject());
        const std::string parentText = parent != nullptr ? std::format("{}{}", SelectDebugText(language, "親の四角: ", "Parent rect: "), parent->GetName())
                                                         : std::string(SelectDebugText(language, "親の四角: 画面", "Parent rect: screen"));
        gui.ShowText(parentText.c_str());
    }

#endif

    ENGINE_REGISTER_COMPONENT(UiText, "UI");
} // namespace Engine
