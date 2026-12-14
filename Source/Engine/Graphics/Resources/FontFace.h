#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <wrl/client.h>

#include "Engine/Graphics/Resources/FontTypes.h"

// <dwrite.h> を含まない（DirectWrite の型は前方宣言だけ）。このヘッダは <wrl/client.h> で Windows のヘッダを引き込むので、
// Graphics/Resources の .cpp と Font.cpp だけが include する（ヘッダは FontTypes.h か、FontFace の前方宣言を使う）
struct IDWriteFactory;
struct IDWriteFontFace;

namespace Engine {
    /// @brief 1 つの字形を 1 ビットにした画素（FontFace::TryRasterizeGlyph の結果）。
    struct GlyphMask {
        std::int32_t m_left = 0;            ///< 画素の箱の左（基準線の原点から、右が正。画素）
        std::int32_t m_top = 0;             ///< 画素の箱の上（基準線の原点から、下が正。字の上の部分は負。画素）
        std::uint32_t m_width = 0;          ///< 画素の箱の幅（空白の字は 0）
        std::uint32_t m_height = 0;         ///< 画素の箱の高さ（空白の字は 0）
        std::vector<std::uint8_t> m_pixels; ///< 1 画素 1 バイトで 0 か 255（255 が字の中）。上の行から、隙間なし
    };

    /// @brief DirectWrite の 1 つの字体（システムのフォントのファミリーと太さ）。字の番号、送りの幅、行の箱を読み、字形を 1 ビットの画素にする。
    /// @note  FontLoader::LoadFace が作る。字形の画素化はファクトリの口（CreateGlyphRunAnalysis）なので、ファクトリも参照の数で持つ
    ///        （FontLoader が先に Finalize しても使える）。メインのスレッドからだけ使う。
    class FontFace final {
    public:
        /// @param factory    DirectWrite のファクトリ（ComPtr で受けて、参照を 1 つ持つ。DX11-RES-003 の形）
        /// @param face       字体（同じく参照を持つ）
        /// @param familyName ファミリーの名前（Error と Warn、インスペクターに出す）
        /// @param weight     太さ
        FontFace(const Microsoft::WRL::ComPtr<IDWriteFactory>& factory, const Microsoft::WRL::ComPtr<IDWriteFontFace>& face, std::wstring familyName,
            FontWeight weight);
        ~FontFace(); // ComPtr を前方宣言の型のまま持つので、.cpp で定義する
        FontFace(const FontFace&) = delete;
        FontFace& operator=(const FontFace&) = delete;

        /// @brief .notdef（字体に無い字の代わりの字形。四角に × など）の字の番号。
        static constexpr std::uint16_t kNotdefGlyphIndex = 0;

        [[nodiscard]] const std::wstring& GetFamilyName() const { return m_familyName; }
        [[nodiscard]] FontWeight GetWeight() const { return m_weight; }
        [[nodiscard]] const FontLineMetrics& GetLineMetrics() const { return m_lineMetrics; }

        /// @brief 字（Unicode のコードポイント）の字の番号。
        /// @return 字体に無ければ std::nullopt（DirectWrite が失敗したときも。そのときは Error を出す）
        [[nodiscard]] std::optional<std::uint16_t> TryGetGlyphIndex(char32_t codepoint) const;

        /// @brief 字形の送りの幅（1 em に対する割合）。
        /// @return DirectWrite が失敗したら Error を出して std::nullopt
        [[nodiscard]] std::optional<float> TryGetAdvance(std::uint16_t glyphIndex) const;

        /// @brief 字形を、1 em = emPixels 画素の大きさで 1 ビットの画素にする（DirectWrite の ALIASED の画素化）。
        /// @param glyphIndex 字の番号
        /// @param emPixels   1 em の画素の数（0 より大きい）
        /// @return 画素（空白の字は大きさ 0）。DirectWrite が失敗したら、API の名前と HRESULT を Error に出して std::nullopt
        [[nodiscard]] std::optional<GlyphMask> TryRasterizeGlyph(std::uint16_t glyphIndex, float emPixels) const;

    private:
        Microsoft::WRL::ComPtr<IDWriteFactory> m_factory; ///< 字形の画素化に使う
        Microsoft::WRL::ComPtr<IDWriteFontFace> m_face;
        std::wstring m_familyName;
        FontWeight m_weight = FontWeight::Normal;
        FontLineMetrics m_lineMetrics; ///< コンストラクタで字体から読む
        float m_designUnitsPerEm = 1.0f;
    };
} // namespace Engine
