#include "Engine/Graphics/Resources/FontFace.h"

#include <format>
#include <string_view>
#include <utility>

#include <dwrite.h>

#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief DirectWrite の呼び出しが失敗したときのログの文（API の名前、HRESULT、ファミリーの名前。DX11-RES-008）。
        [[nodiscard]] std::string FormatDirectWriteFailure(std::string_view api, HRESULT result, const std::wstring& familyName) {
            return std::format("failed: {} (hr=0x{:08X}, font '{}').", api, static_cast<unsigned int>(result), WideToUtf8(familyName));
        }
    } // namespace

    FontFace::FontFace(const Microsoft::WRL::ComPtr<IDWriteFactory>& factory, const Microsoft::WRL::ComPtr<IDWriteFontFace>& face, std::wstring familyName,
        FontWeight weight)
        : m_factory(factory), m_face(face), m_familyName(std::move(familyName)), m_weight(weight) {
        DWRITE_FONT_METRICS metrics{};
        m_face->GetMetrics(&metrics);
        // designUnitsPerEm が 0 の字体は無い前提だが、0 で割らないように 1 にする
        m_designUnitsPerEm = metrics.designUnitsPerEm > 0 ? static_cast<float>(metrics.designUnitsPerEm) : 1.0f;
        m_lineMetrics.m_ascent = static_cast<float>(metrics.ascent) / m_designUnitsPerEm;
        m_lineMetrics.m_descent = static_cast<float>(metrics.descent) / m_designUnitsPerEm;
        m_lineMetrics.m_lineGap = static_cast<float>(metrics.lineGap) / m_designUnitsPerEm;
    }

    FontFace::~FontFace() = default;

    std::optional<std::uint16_t> FontFace::TryGetGlyphIndex(char32_t codepoint) const {
        const UINT32 codepointValue = static_cast<UINT32>(codepoint);
        UINT16 glyphIndex = 0;
        const HRESULT result = m_face->GetGlyphIndices(&codepointValue, 1, &glyphIndex);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("IDWriteFontFace::GetGlyphIndices", result, m_familyName));
            return std::nullopt;
        }
        // 字体の cmap に無い字は 0（.notdef）になる
        if (glyphIndex == kNotdefGlyphIndex) {
            return std::nullopt;
        }
        return glyphIndex;
    }

    std::optional<float> FontFace::TryGetAdvance(std::uint16_t glyphIndex) const {
        const UINT16 glyphIndexValue = glyphIndex;
        DWRITE_GLYPH_METRICS metrics{};
        const HRESULT result = m_face->GetDesignGlyphMetrics(&glyphIndexValue, 1, &metrics, FALSE);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("IDWriteFontFace::GetDesignGlyphMetrics", result, m_familyName));
            return std::nullopt;
        }
        return static_cast<float>(metrics.advanceWidth) / m_designUnitsPerEm;
    }

    std::optional<GlyphMask> FontFace::TryRasterizeGlyph(std::uint16_t glyphIndex, float emPixels) const {
        const UINT16 glyphIndexValue = glyphIndex;
        const FLOAT advance = 0.0f;
        DWRITE_GLYPH_RUN glyphRun{};
        glyphRun.fontFace = m_face.Get();
        glyphRun.fontEmSize = emPixels;
        glyphRun.glyphCount = 1;
        glyphRun.glyphIndices = &glyphIndexValue;
        glyphRun.glyphAdvances = &advance;
        // ALIASED は、画素ごとに 0 か 255 の 1 ビットにする（SDF は、この形からの距離で作る）。原点は基準線の上の (0, 0)
        Microsoft::WRL::ComPtr<IDWriteGlyphRunAnalysis> analysis;
        HRESULT result = m_factory->CreateGlyphRunAnalysis(&glyphRun, 1.0f, nullptr, DWRITE_RENDERING_MODE_ALIASED, DWRITE_MEASURING_MODE_NATURAL, 0.0f,
            0.0f, analysis.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("IDWriteFactory::CreateGlyphRunAnalysis", result, m_familyName));
            return std::nullopt;
        }
        RECT bounds{};
        result = analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("IDWriteGlyphRunAnalysis::GetAlphaTextureBounds", result, m_familyName));
            return std::nullopt;
        }
        GlyphMask mask;
        // 空白の字は箱が空（左 ≥ 右）になる。画素は持たない
        if (bounds.right <= bounds.left || bounds.bottom <= bounds.top) {
            return mask;
        }
        mask.m_left = bounds.left;
        mask.m_top = bounds.top;
        mask.m_width = static_cast<std::uint32_t>(bounds.right - bounds.left);
        mask.m_height = static_cast<std::uint32_t>(bounds.bottom - bounds.top);
        mask.m_pixels.resize(static_cast<std::size_t>(mask.m_width) * mask.m_height);
        result = analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &bounds, mask.m_pixels.data(), static_cast<UINT32>(mask.m_pixels.size()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatDirectWriteFailure("IDWriteGlyphRunAnalysis::CreateAlphaTexture", result, m_familyName));
            return std::nullopt;
        }
        return mask;
    }
} // namespace Engine
