#include "Engine/Scene/Components/WorldText.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <utility>

#include "Engine/Graphics/Font.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Scene/UiLayout.h"
#include "Engine/Scene/ViewportInfo.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/StringConvert.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

#if ENGINE_DEBUG_TOOLS
#include <format>
#include <string>

#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace {
    /// @brief インスペクターの欄の範囲と速さ（字の大きさ・縁取り・幅・余白は字の単位、距離は m）。
    constexpr float kFontSizeDragSpeed = 0.5f;
    constexpr float kMinFontSizeField = 0.01f;
    constexpr float kOutlineDragSpeed = 0.05f;
    constexpr float kMaxOutlineField = 64.0f;
    constexpr float kLineSpacingDragSpeed = 0.01f;
    constexpr float kMinLineSpacingField = 0.1f;
    constexpr float kMaxLineSpacingField = 4.0f;
    constexpr float kWidthDragSpeed = 1.0f;
    constexpr float kPivotDragSpeed = 0.005f;
    constexpr float kDepthBiasDragSpeed = 0.005f;
    constexpr float kDistanceDragSpeed = 0.1f;
} // namespace

namespace Engine {
    namespace {
        /// 字の大きさの上限（1 em。UiText と同じ）
        constexpr float kMaxFontSize = 1024.0f;

        /// @brief 有限で、0〜1 に入るか。
        [[nodiscard]] bool IsFiniteInUnitRange(float value) { return std::isfinite(value) && value >= 0.0f && value <= 1.0f; }

        /// @brief 色の各成分が有限で 0〜1 か。
        [[nodiscard]] bool IsUsableColor(const Vector4& color) {
            return IsFiniteInUnitRange(color.x) && IsFiniteInUnitRange(color.y) && IsFiniteInUnitRange(color.z) && IsFiniteInUnitRange(color.w);
        }

        /// @brief 有限で 0 以上か。
        [[nodiscard]] bool IsFiniteNonNegative(float value) { return std::isfinite(value) && value >= 0.0f; }

        /// @brief 改行とタブなどの制御文字か（アトラスに入れない。UiText と同じ）。
        [[nodiscard]] bool IsControlCharacter(char32_t codepoint) { return codepoint < 0x20 || codepoint == 0x7F; }

        /// @brief 横の揃えの割合（左 0、真ん中 0.5、右 1）。
        [[nodiscard]] float GetAlignmentFactor(UiTextHorizontalAlignment alignment) {
            switch (alignment) {
            case UiTextHorizontalAlignment::Center:
                return 0.5f;
            case UiTextHorizontalAlignment::Right:
                return 1.0f;
            case UiTextHorizontalAlignment::Left:
            default:
                return 0.0f;
            }
        }
    } // namespace

    WorldText::WorldText() = default;

    WorldText::~WorldText() = default;

    void WorldText::SetText(std::wstring text) {
        m_text = std::move(text);
        m_codepoints = DecodeUtf16(m_text);
        EnsureGlyphs();
    }

    void WorldText::SetFont(std::shared_ptr<Font> font) {
        m_font = std::move(font);
        EnsureGlyphs();
    }

    void WorldText::SetFontSize(float fontSize) {
        const bool isUsable = std::isfinite(fontSize) && fontSize > 0.0f && fontSize <= kMaxFontSize;
        ENGINE_ASSERT(isUsable, "A world text font size must be greater than 0 and at most 1024.");
        if (!isUsable) {
            return;
        }
        m_fontSize = fontSize;
    }

    void WorldText::SetColor(const Vector4& color) {
        const bool isUsable = IsUsableColor(color);
        ENGINE_ASSERT(isUsable, "A world text color must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_color = color;
    }

    void WorldText::SetOutlineColor(const Vector4& color) {
        const bool isUsable = IsUsableColor(color);
        ENGINE_ASSERT(isUsable, "A world text outline color must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_outlineColor = color;
    }

    void WorldText::SetOutlineWidth(float width) {
        const bool isUsable = IsFiniteNonNegative(width);
        ENGINE_ASSERT(isUsable, "A world text outline width must be finite and 0 or more.");
        if (!isUsable) {
            return;
        }
        m_outlineWidth = width;
    }

    void WorldText::SetLineSpacing(float lineSpacing) {
        const bool isUsable = std::isfinite(lineSpacing) && lineSpacing > 0.0f;
        ENGINE_ASSERT(isUsable, "A world text line spacing must be finite and greater than 0.");
        if (!isUsable) {
            return;
        }
        m_lineSpacing = lineSpacing;
    }

    void WorldText::SetMaxWidth(float maxWidth) {
        const bool isUsable = IsFiniteNonNegative(maxWidth);
        ENGINE_ASSERT(isUsable, "A world text max width must be finite and 0 or more.");
        if (!isUsable) {
            return;
        }
        m_maxWidth = maxWidth;
    }

    void WorldText::SetPivot(const Vector2& pivot) {
        const bool isUsable = std::isfinite(pivot.x) && std::isfinite(pivot.y);
        ENGINE_ASSERT(isUsable, "A world text pivot must be finite.");
        if (!isUsable) {
            return;
        }
        m_pivot = pivot;
    }

    void WorldText::SetDepthBias(float depthBias) {
        const bool isUsable = IsFiniteNonNegative(depthBias);
        ENGINE_ASSERT(isUsable, "A world text depth bias must be finite and 0 or more.");
        if (!isUsable) {
            return;
        }
        m_depthBias = depthBias;
    }

    void WorldText::SetBackgroundColor(const Vector4& color) {
        const bool isUsable = IsUsableColor(color);
        ENGINE_ASSERT(isUsable, "A world text background color must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_backgroundColor = color;
    }

    void WorldText::SetBackgroundPadding(float padding) {
        const bool isUsable = IsFiniteNonNegative(padding);
        ENGINE_ASSERT(isUsable, "A world text background padding must be finite and 0 or more.");
        if (!isUsable) {
            return;
        }
        m_backgroundPadding = padding;
    }

    void WorldText::SetFadeStartDistance(float distance) {
        const bool isUsable = IsFiniteNonNegative(distance);
        ENGINE_ASSERT(isUsable, "A world text fade start distance must be finite and 0 or more.");
        if (!isUsable) {
            return;
        }
        m_fadeStartDistance = distance;
    }

    void WorldText::SetFadeEndDistance(float distance) {
        const bool isUsable = IsFiniteNonNegative(distance);
        ENGINE_ASSERT(isUsable, "A world text fade end distance must be finite and 0 or more.");
        if (!isUsable) {
            return;
        }
        m_fadeEndDistance = distance;
    }

    float WorldText::ComputeEffectiveOutlineWidth() const {
        if (m_font == nullptr || !(m_outlineColor.w > 0.0f) || !(m_outlineWidth > 0.0f)) {
            return 0.0f;
        }
        // UiText と同じ上限（SDF の広がりから、滑らかにする 1 画素を残した所まで）
        const FontAtlasSettings& atlas = m_font->GetAtlasSettings();
        const float maxWidth = static_cast<float>(atlas.m_spreadPixels - 1) / static_cast<float>(atlas.m_emPixels) * m_fontSize;
        return std::min(m_outlineWidth, maxWidth);
    }

    std::vector<WorldTextGlyph> WorldText::BuildGlyphs() const {
        std::vector<WorldTextGlyph> glyphs;
        if (m_font == nullptr || m_codepoints.empty()) {
            return glyphs;
        }
        // 字ごとの送りの幅（アトラスに無い字は 0。制御文字は並べ方が飛ばす。UiText と同じ）
        std::vector<float> advances(m_codepoints.size(), 0.0f);
        for (std::size_t index = 0; index < m_codepoints.size(); ++index) {
            if (const GlyphInfo* const glyph = m_font->FindGlyph(m_codepoints[index])) {
                advances[index] = glyph->m_advance;
            }
        }
        // 左揃え・上揃えで並べ、行ごとの幅から字の塊の幅を決めてから、横の揃えを行ごとに掛ける（塊の幅は字に合わせて決まり、折り返しの幅より狭いこともある）
        UiTextStyle style;
        style.m_fontSize = m_fontSize;
        style.m_lineSpacing = m_lineSpacing;
        style.m_horizontalAlignment = UiTextHorizontalAlignment::Left;
        style.m_verticalAlignment = UiTextVerticalAlignment::Top;
        style.m_isWrapEnabled = m_maxWidth > 0.0f;
        const FontLineMetrics& lineMetrics = m_font->GetLineMetrics();
        const UiTextLayoutResult layout = LayoutUiText(m_codepoints, advances, lineMetrics, style, Vector2(m_maxWidth, 0.0f));
        if (layout.m_lineCount == 0) {
            return glyphs;
        }
        const float lineHeight = (lineMetrics.m_ascent + lineMetrics.m_descent + lineMetrics.m_lineGap) * m_fontSize * m_lineSpacing;
        const float firstBaseline = lineMetrics.m_ascent * m_fontSize;
        const auto lineOf = [&](const UiTextGlyphPlacement& placement) {
            const float line = lineHeight > 0.0f ? std::round((placement.m_origin.y - firstBaseline) / lineHeight) : 0.0f;
            return static_cast<std::size_t>(std::clamp(line, 0.0f, static_cast<float>(layout.m_lineCount - 1)));
        };
        // 行の幅 = 画素を持つ字の送りの右の端の最大（行の終わりの空白を数えない）
        std::vector<float> lineWidths(layout.m_lineCount, 0.0f);
        for (const UiTextGlyphPlacement& placement : layout.m_glyphs) {
            const GlyphInfo* const glyph = m_font->FindGlyph(m_codepoints[placement.m_index]);
            if (glyph != nullptr && glyph->m_hasImage) {
                float& width = lineWidths[lineOf(placement)];
                width = std::max(width, placement.m_origin.x + glyph->m_advance * m_fontSize);
            }
        }
        const float blockWidth = *std::max_element(lineWidths.begin(), lineWidths.end());
        const float blockHeight = static_cast<float>(layout.m_lineCount - 1) * lineHeight + (lineMetrics.m_ascent + lineMetrics.m_descent) * m_fontSize;
        const float alignment = GetAlignmentFactor(m_horizontalAlignment);
        const Vector2 pivotPoint(m_pivot.x * blockWidth, m_pivot.y * blockHeight);

        // 地の板（字の塊の四角を余白の分だけ広げた、色だけの四角）
        if (m_backgroundColor.w > 0.0f) {
            WorldTextGlyph background;
            background.m_rect = Vector4(-m_backgroundPadding - pivotPoint.x, -m_backgroundPadding - pivotPoint.y, blockWidth + m_backgroundPadding - pivotPoint.x,
                blockHeight + m_backgroundPadding - pivotPoint.y);
            background.m_color = m_backgroundColor;
            glyphs.push_back(background);
        }
        const float outlineWidth = ComputeEffectiveOutlineWidth();
        const bool hasOutline = outlineWidth > 0.0f;
        if (!(m_color.w > 0.0f) && !hasOutline) {
            return glyphs;
        }
        // 縁取りの外の縁の SDF の値（UiText と同じ式）
        const FontAtlasSettings& atlas = m_font->GetAtlasSettings();
        const float outlineEdge = 0.5f - outlineWidth * static_cast<float>(atlas.m_emPixels) / m_fontSize / (2.0f * static_cast<float>(atlas.m_spreadPixels));
        const auto appendGlyphs = [&](const Vector4& glyphColor, const Vector4& outlineColor, float overlayFillAlpha) {
            for (const UiTextGlyphPlacement& placement : layout.m_glyphs) {
                const GlyphInfo* const glyph = m_font->FindGlyph(m_codepoints[placement.m_index]);
                if (glyph == nullptr || !glyph->m_hasImage) {
                    continue;
                }
                const float shift = (blockWidth - lineWidths[lineOf(placement)]) * alignment;
                const float left = placement.m_origin.x + shift + glyph->m_planeRect.x * m_fontSize - pivotPoint.x;
                const float top = placement.m_origin.y + glyph->m_planeRect.y * m_fontSize - pivotPoint.y;
                WorldTextGlyph item;
                item.m_rect = Vector4(left, top, left + glyph->m_planeRect.z * m_fontSize, top + glyph->m_planeRect.w * m_fontSize);
                item.m_uvRect = glyph->m_uvRect;
                item.m_color = glyphColor;
                item.m_outlineColor = outlineColor;
                item.m_texture = m_font->GetPageTexture(glyph->m_page);
                item.m_outlineEdge = outlineEdge;
                item.m_overlayFillAlpha = overlayFillAlpha;
                glyphs.push_back(item);
            }
        };
        const Vector4 noColor(0.0f, 0.0f, 0.0f, 0.0f);
        if (hasOutline) {
            // 縁取りを先に全部、字の中を後に（UiText と同じ。縁取りの回には、後で上に重ねる字の A を渡す）
            appendGlyphs(Vector4(m_color.x, m_color.y, m_color.z, 0.0f), m_outlineColor, m_color.w);
            appendGlyphs(m_color, noColor, 0.0f);
        }
        else {
            appendGlyphs(m_color, noColor, 0.0f);
        }
        return glyphs;
    }

    void WorldText::Submit(RenderQueue& queue) const {
        const std::vector<WorldTextGlyph> glyphs = BuildGlyphs();
        if (glyphs.empty()) {
            return;
        }
        WorldTextItem item;
        item.m_anchor = GetTransform().GetWorldPosition();
        item.m_sizeMode = m_sizeMode;
        // 画面で一定の倍率は、画面の UI と同じ（基準の解像度の画素 → 画面の画素）。画面の大きさが無い使い手（Tests12 の harness）では 1
        const ViewportInfo& viewport = GetServices().GetViewport();
        const float canvasScale = ComputeUiCanvasScale(viewport.m_width, viewport.m_height, GetScene().GetUiCanvasSettings());
        item.m_screenScale = canvasScale > 0.0f ? canvasScale : 1.0f;
        item.m_depthBias = m_depthBias;
        item.m_isOccluded = m_isOccluded;
        item.m_fadeStartDistance = m_fadeStartDistance;
        item.m_fadeEndDistance = m_fadeEndDistance;
        queue.SubmitWorldText(item, glyphs);
    }

    void WorldText::EnsureGlyphs() {
        if (m_font == nullptr || m_codepoints.empty()) {
            return;
        }
        std::u32string printable;
        printable.reserve(m_codepoints.size());
        std::copy_if(m_codepoints.begin(), m_codepoints.end(), std::back_inserter(printable), [](char32_t codepoint) { return !IsControlCharacter(codepoint); });
        (void)m_font->EnsureGlyphs(printable);
    }

    void WorldText::Describe(TypeBuilder<WorldText>& t) {
        // フォント（資産の欄）は文より先に入れる（字をアトラスに入れ直さないように。UiText と同じ）
        ENGINE_PROPERTY(t, "font", GetFont, SetFont).Label("フォント", "Font");
        ENGINE_PROPERTY(t, "text", GetText, SetText).Label("文", "Text");
        ENGINE_PROPERTY(t, "sizeMode", GetSizeMode, SetSizeMode)
            .Label("大きさの形", "Size mode")
            .Tooltip("画面で一定（単位は基準の解像度の画素）か、世界の大きさ（単位は m）", "Constant on screen (reference pixels) or world size (meters)")
            .Enum({ EnumItem(WorldTextSizeMode::ScreenConstant, "ScreenConstant", "画面で一定", "Screen constant"),
                EnumItem(WorldTextSizeMode::World, "World", "世界の大きさ", "World") });
        ENGINE_PROPERTY(t, "fontSize", GetFontSize, SetFontSize).Label("字の大きさ", "Font size").Speed(kFontSizeDragSpeed).DragRange(kMinFontSizeField, kMaxFontSize).MinExclusive(0.0).Max(kMaxFontSize);
        ENGINE_PROPERTY(t, "color", GetColor, SetColor).Label("色", "Color").Color().Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "outlineColor", GetOutlineColor, SetOutlineColor).Label("縁取りの色", "Outline color").Color().Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "outlineWidth", GetOutlineWidth, SetOutlineWidth).Label("縁取りの太さ", "Outline width").Speed(kOutlineDragSpeed).DragRange(0.0, kMaxOutlineField).Min(0.0);
        ENGINE_PROPERTY(t, "horizontalAlignment", GetHorizontalAlignment, SetHorizontalAlignment)
            .Label("横の揃え", "Horizontal alignment")
            .Enum({ EnumItem(UiTextHorizontalAlignment::Left, "Left", "Left", "Left"), EnumItem(UiTextHorizontalAlignment::Center, "Center", "Center", "Center"),
                EnumItem(UiTextHorizontalAlignment::Right, "Right", "Right", "Right") });
        ENGINE_PROPERTY(t, "lineSpacing", GetLineSpacing, SetLineSpacing)
            .Label("行の間隔", "Line spacing")
            .Speed(kLineSpacingDragSpeed)
            .DragRange(kMinLineSpacingField, kMaxLineSpacingField)
            .MinExclusive(0.0);
        ENGINE_PROPERTY(t, "maxWidth", GetMaxWidth, SetMaxWidth)
            .Label("折り返しの幅", "Max width")
            .Tooltip("0 なら改行の所だけで行を変える", "0 breaks lines only at newlines")
            .Speed(kWidthDragSpeed)
            .Min(0.0);
        ENGINE_PROPERTY(t, "pivot", GetPivot, SetPivot).Label("ピボット", "Pivot").Speed(kPivotDragSpeed);
        ENGINE_PROPERTY(t, "occluded", IsOccluded, SetOccluded).Label("物の陰に隠れる", "Occluded");
        ENGINE_PROPERTY(t, "depthBias", GetDepthBias, SetDepthBias)
            .Label("深度のずらし", "Depth bias")
            .Tooltip("物の陰を比べる深さを、カメラの方へ寄せる量（m）", "Moves the occlusion depth toward the camera (meters)")
            .Speed(kDepthBiasDragSpeed)
            .Min(0.0);
        ENGINE_PROPERTY(t, "backgroundColor", GetBackgroundColor, SetBackgroundColor).Label("地の板の色", "Background color").Color().Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "backgroundPadding", GetBackgroundPadding, SetBackgroundPadding).Label("地の板の余白", "Background padding").Speed(kOutlineDragSpeed).Min(0.0);
        ENGINE_PROPERTY(t, "fadeStartDistance", GetFadeStartDistance, SetFadeStartDistance).Label("消え始める距離", "Fade start distance").Speed(kDistanceDragSpeed).Min(0.0);
        ENGINE_PROPERTY(t, "fadeEndDistance", GetFadeEndDistance, SetFadeEndDistance)
            .Label("消え終わる距離", "Fade end distance")
            .Tooltip("0 なら遠さで消さない", "0 disables the distance fade")
            .Speed(kDistanceDragSpeed)
            .Min(0.0);
    }

#if ENGINE_DEBUG_TOOLS
    void WorldText::OnDebugGui(IDebugGui& gui) {
        // 値の欄は欄の表（Describe）が出す。ここはフォント（資産）だけ（UiText と同じ）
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
    }
#endif

    ENGINE_REGISTER_COMPONENT(WorldText, "UI");
} // namespace Engine
