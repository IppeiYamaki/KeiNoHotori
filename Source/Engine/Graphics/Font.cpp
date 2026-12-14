#include "Engine/Graphics/Font.h"

#include <algorithm>
#include <format>
#include <utility>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Resources/FontFace.h"
#include "Engine/Graphics/Resources/SignedDistanceField.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// 字と字の間（右と下）に空ける画素（双線形で、隣の字の画素を読まないため）
        constexpr std::uint32_t kGlyphGutter = 1;

        /// @brief 制御文字（U+0000〜U+001F と U+007F。改行とタブを含む）か。アトラスには入れない。
        [[nodiscard]] bool IsControlCharacter(char32_t codepoint) { return codepoint < 0x20 || codepoint == 0x7F; }

        /// @brief 負の数も小さい側へ丸める割り算（字形の箱は、基準線の上が負）。
        [[nodiscard]] int FloorDivide(int value, int divisor) { return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor); }

        /// @brief 大きい側へ丸める割り算。
        [[nodiscard]] int CeilDivide(int value, int divisor) { return -FloorDivide(-value, divisor); }
    } // namespace

    bool IsValidFontAtlasSettings(const FontAtlasSettings& settings) {
        const bool isEmValid = settings.m_emPixels >= 8 && settings.m_emPixels <= 256;
        const bool isSpreadValid = settings.m_spreadPixels >= 1 && settings.m_spreadPixels <= settings.m_emPixels / 4;
        const bool isSupersampleValid = settings.m_supersample >= 1 && settings.m_supersample <= 8;
        // ページは、1 em の字に広がりの余白と隙間を足した四角より大きくする（1 em に収まる字は、どれも空のページに入る）
        const bool isPageValid = settings.m_pageSize >= 64 && settings.m_pageSize <= 4096 &&
            settings.m_pageSize > settings.m_emPixels + settings.m_spreadPixels * 2 + kGlyphGutter;
        return isEmValid && isSpreadValid && isSupersampleValid && isPageValid;
    }

    Font::Font(GraphicsDevice& device, std::unique_ptr<FontFace> face, const FontAtlasSettings& settings)
        : m_device(&device), m_face(std::move(face)), m_settings(settings) {
        ENGINE_ASSERT(m_face != nullptr, "Font needs a font face.");
        if (!IsValidFontAtlasSettings(m_settings)) {
            ENGINE_ASSERT(false, "FontAtlasSettings is invalid. The default settings are used.");
            m_settings = FontAtlasSettings{};
        }
    }

    Font::~Font() = default;

    bool Font::EnsureGlyphs(std::span<const char32_t> codepoints) {
        bool hasAddedAll = true;
        for (const char32_t codepoint : codepoints) {
            if (IsControlCharacter(codepoint)) {
                continue;
            }
            // 入っている字は作り直さない（作れなかった字は、そのまま false にする）
            if (m_glyphs.contains(codepoint)) {
                hasAddedAll = hasAddedAll && !m_failedCodepoints.contains(codepoint);
                continue;
            }
            if (!AddGlyph(codepoint)) {
                m_failedCodepoints.insert(codepoint);
                hasAddedAll = false;
            }
        }
        return hasAddedAll;
    }

    const GlyphInfo* Font::FindGlyph(char32_t codepoint) const {
        const auto found = m_glyphs.find(codepoint);
        return found != m_glyphs.end() ? &found->second : nullptr;
    }

    const Texture* Font::GetPageTexture(std::size_t page) const {
        if (page >= m_pages.size()) {
            ENGINE_ASSERT(false, "Font::GetPageTexture page is out of range.");
            return nullptr;
        }
        return m_pages[page].get();
    }

    const FontLineMetrics& Font::GetLineMetrics() const { return m_face->GetLineMetrics(); }

    const std::wstring& Font::GetFamilyName() const { return m_face->GetFamilyName(); }

    FontWeight Font::GetWeight() const { return m_face->GetWeight(); }

    bool Font::AddGlyph(char32_t codepoint) {
        const std::string familyText = WideToUtf8(m_face->GetFamilyName());
        const unsigned int codepointValue = static_cast<unsigned int>(codepoint);
        GlyphInfo info;
        // 字体に無い字は .notdef で描き、抜けた字が目で分かるようにする（字ごとに 1 回。表に入れるので、2 回目は来ない）
        std::uint16_t glyphIndex = FontFace::kNotdefGlyphIndex;
        if (const std::optional<std::uint16_t> found = m_face->TryGetGlyphIndex(codepoint)) {
            glyphIndex = *found;
        }
        else {
            ENGINE_LOG_WARN(std::format("glyph U+{:04X} is not in font '{}'. The .notdef glyph is used.", codepointValue, familyText));
        }
        if (const std::optional<float> advance = m_face->TryGetAdvance(glyphIndex)) {
            info.m_advance = *advance;
        }
        else {
            m_glyphs.emplace(codepoint, info);
            return false;
        }
        if (m_device == nullptr) {
            if (!m_hasReportedDetachedDevice) {
                ENGINE_LOG_ERROR(std::format("failed: font '{}' cannot add glyphs after AssetManager::Finalize (U+{:04X}).", familyText, codepointValue));
                m_hasReportedDetachedDevice = true;
            }
            m_glyphs.emplace(codepoint, info);
            return false;
        }

        // 1 em = 1 em の画素 × 倍率 で 1 ビットにする
        const int supersample = static_cast<int>(m_settings.m_supersample);
        const std::optional<GlyphMask> mask = m_face->TryRasterizeGlyph(glyphIndex, static_cast<float>(m_settings.m_emPixels * m_settings.m_supersample));
        if (!mask) {
            m_glyphs.emplace(codepoint, info);
            return false;
        }
        // 空白の字は、送りの幅だけを持つ
        if (mask->m_width == 0 || mask->m_height == 0) {
            m_glyphs.emplace(codepoint, info);
            return true;
        }

        // SDF の画素の境目にそろえ、広がりの分の余白を足した格子に置く（字形の箱の左上は、基準線の原点から見た位置）
        const int padding = static_cast<int>(m_settings.m_spreadPixels) * supersample;
        const int gridLeft = FloorDivide(mask->m_left, supersample) * supersample - padding;
        const int gridTop = FloorDivide(mask->m_top, supersample) * supersample - padding;
        const int gridRight = CeilDivide(mask->m_left + static_cast<int>(mask->m_width), supersample) * supersample + padding;
        const int gridBottom = CeilDivide(mask->m_top + static_cast<int>(mask->m_height), supersample) * supersample + padding;
        const std::uint32_t gridWidth = static_cast<std::uint32_t>(gridRight - gridLeft);
        const std::uint32_t gridHeight = static_cast<std::uint32_t>(gridBottom - gridTop);
        std::vector<std::uint8_t> grid(static_cast<std::size_t>(gridWidth) * gridHeight, 0);
        const std::size_t offsetX = static_cast<std::size_t>(mask->m_left - gridLeft);
        const std::size_t offsetY = static_cast<std::size_t>(mask->m_top - gridTop);
        for (std::uint32_t row = 0; row < mask->m_height; ++row) {
            const auto source = mask->m_pixels.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(row) * mask->m_width);
            std::copy(source, source + mask->m_width, grid.begin() + static_cast<std::ptrdiff_t>((offsetY + row) * gridWidth + offsetX));
        }
        const SignedDistanceFieldImage sdf =
            BuildSignedDistanceField(grid, gridWidth, gridHeight, m_settings.m_supersample, static_cast<float>(m_settings.m_spreadPixels));
        if (sdf.m_pixels.empty()) {
            m_glyphs.emplace(codepoint, info);
            return false;
        }

        // 空のページにも入らない字は、ページを足し続けないように断る
        if (sdf.m_width + kGlyphGutter > m_settings.m_pageSize || sdf.m_height + kGlyphGutter > m_settings.m_pageSize) {
            ENGINE_LOG_ERROR(std::format("failed: glyph U+{:04X} of font '{}' ({} x {}) does not fit in an atlas page ({} x {}).", codepointValue, familyText, sdf.m_width,
                sdf.m_height, m_settings.m_pageSize, m_settings.m_pageSize));
            m_glyphs.emplace(codepoint, info);
            return false;
        }
        std::uint32_t page = 0;
        std::uint32_t x = 0;
        std::uint32_t y = 0;
        if (!TryAllocate(sdf.m_width, sdf.m_height, page, x, y)) {
            ENGINE_LOG_ERROR(std::format("failed: no atlas page for glyph U+{:04X} of font '{}'.", codepointValue, familyText));
            m_glyphs.emplace(codepoint, info);
            return false;
        }
        if (!m_pages[page]->WriteR8Region(*m_device, x, y, sdf.m_width, sdf.m_height, sdf.m_pixels)) {
            ENGINE_LOG_ERROR(std::format("failed: glyph U+{:04X} of font '{}' could not be written to the atlas.", codepointValue, familyText));
            m_glyphs.emplace(codepoint, info);
            return false;
        }

        const float pageSize = static_cast<float>(m_settings.m_pageSize);
        const float emPixels = static_cast<float>(m_settings.m_emPixels);
        info.m_page = page;
        info.m_uvRect = Vector4(static_cast<float>(x) / pageSize, static_cast<float>(y) / pageSize, static_cast<float>(x + sdf.m_width) / pageSize,
            static_cast<float>(y + sdf.m_height) / pageSize);
        info.m_planeRect = Vector4(static_cast<float>(gridLeft / supersample) / emPixels, static_cast<float>(gridTop / supersample) / emPixels,
            static_cast<float>(sdf.m_width) / emPixels, static_cast<float>(sdf.m_height) / emPixels);
        info.m_hasImage = true;
        m_glyphs.emplace(codepoint, info);
        return true;
    }

    bool Font::TryAllocate(std::uint32_t width, std::uint32_t height, std::uint32_t& outPage, std::uint32_t& outX, std::uint32_t& outY) {
        const std::uint32_t cellWidth = width + kGlyphGutter;
        const std::uint32_t cellHeight = height + kGlyphGutter;
        if (cellWidth > m_settings.m_pageSize || cellHeight > m_settings.m_pageSize) {
            return false;
        }
        if (m_pages.empty() && !TryAddPage()) {
            return false;
        }
        // 今の棚の右に入らなければ、今の棚の下に新しい棚を作る
        if (m_shelfX + cellWidth > m_settings.m_pageSize) {
            m_shelfY += m_shelfHeight;
            m_shelfX = 0;
            m_shelfHeight = 0;
        }
        // 新しい棚がページの下に入らなければ、ページを足す（足したページの棚は、上の左から）
        if (m_shelfY + cellHeight > m_settings.m_pageSize && !TryAddPage()) {
            return false;
        }
        outPage = static_cast<std::uint32_t>(m_pages.size() - 1);
        outX = m_shelfX;
        outY = m_shelfY;
        m_shelfX += cellWidth;
        m_shelfHeight = std::max(m_shelfHeight, cellHeight);
        return true;
    }

    bool Font::TryAddPage() {
        if (m_device == nullptr) {
            return false;
        }
        auto page = std::make_unique<Texture>();
        if (!page->CreateWritableR8(*m_device, m_settings.m_pageSize, m_settings.m_pageSize)) {
            return false;
        }
        m_pages.push_back(std::move(page));
        m_shelfX = 0;
        m_shelfY = 0;
        m_shelfHeight = 0;
        return true;
    }
} // namespace Engine
