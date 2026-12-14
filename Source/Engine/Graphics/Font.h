#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Engine/Graphics/Resources/FontTypes.h"
#include "Engine/Utility/Math/Vector4.h"

// FontFace.h を含まない（<wrl/client.h> で Windows のヘッダを引き込むため。Scene の UiText.cpp が、このヘッダを include する）

namespace Engine {
    class FontFace;
    class GraphicsDevice;
    class Texture;

    /// @brief 字のアトラスの決まり（Font が字形を SDF にしてページに入れるときの大きさ）。
    struct FontAtlasSettings {
        std::uint32_t m_emPixels = 48;    ///< 1 em の SDF の画素の数（8〜256）
        std::uint32_t m_spreadPixels = 6; ///< 縁から内と外へ測る距離（SDF の画素。1〜1 em の 1/4）。縁取りの上限も、これで決まる
        std::uint32_t m_supersample = 4;  ///< 字形を 1 ビットにするときの倍率（1〜8。1 em = m_emPixels × m_supersample 画素で画素化する）
        std::uint32_t m_pageSize = 2048;  ///< ページの 1 辺の画素の数（64〜4096。1 em ＋ 広がり × 2 ＋ 隙間より大きい）
    };

    /// @brief アトラスの決まりが使える値か（各項目の範囲の中で、ページに 1 em ＋ 広がり × 2 ＋ 1 画素の字が入る）。
    [[nodiscard]] bool IsValidFontAtlasSettings(const FontAtlasSettings& settings);

    /// @brief アトラスに入れた 1 つの字。
    struct GlyphInfo {
        std::uint32_t m_page = 0; ///< 字の画素のあるページ（m_hasImage のときだけ意味がある）
        Vector4 m_uvRect;         ///< ページの中の UV の四角（左上の u, v と右下の u, v。FW の UV の決まり）
        Vector4 m_planeRect;      ///< 字の四角（基準線の原点から見た左、上、幅、高さ。1 em に対する割合。y は下が正なので、上は負）
        float m_advance = 0.0f;   ///< 送りの幅（1 em に対する割合）
        bool m_hasImage = false;  ///< 画素を持つか（空白の字と、作れなかった字は false で、送りの幅だけを持つ）
    };

    /// @brief 1 つの字体と、その字を SDF にして入れるアトラス（使う字だけを、求められたときに入れる）。画面の字の UiText が使う。
    /// @note  AssetManager::LoadFont で読む（同じファミリーと太さは共有する）。ページは R8 のテクスチャ（Texture::CreateWritableR8）で、
    ///        満ちたら同じ大きさのページを足す。字を消す口は無い（Font を手放すと全部消える）。
    ///        デバイスは借用（AssetManager::Finalize が DetachDevice を呼ぶので、その後はデバイスに触らない）。メインのスレッドからだけ使う。
    class Font final {
    public:
        /// @param device   ページを作り、範囲を書くデバイス（借用。DetachDevice まで）
        /// @param face     字体（所有する。nullptr はアサート）
        /// @param settings アトラスの決まり（使えない値はアサートし、既定の値にする）
        Font(GraphicsDevice& device, std::unique_ptr<FontFace> face, const FontAtlasSettings& settings = {});
        ~Font(); // FontFace を前方宣言のまま持つので、.cpp で定義する
        Font(const Font&) = delete;
        Font& operator=(const Font&) = delete;

        /// @brief まだアトラスに無い字を、字形の画素化 → SDF → 棚詰めで入れる（その場でページの範囲を書く）。
        /// @param codepoints 字（Unicode のコードポイント）。制御文字（U+0000〜U+001F と U+007F）は入れずに飛ばす
        /// @return 求めた字が全部、描ける形で入っていれば true（空白の字は送りの幅だけで入れたことになる）
        /// @note  字体に無い字は .notdef の字形で入れ、字ごとに 1 回だけ Warn を出す。画素化、ページの作成、範囲の書き込みに失敗した字と、
        ///        空のページにも入らない大きさの字は、送りの幅だけの字として入れ、字ごとに 1 回だけ Error を出す。DetachDevice の後に求められた字も
        ///        送りの幅だけの字として入れるが、Error は Font ごとに 1 回だけ出す。どちらも、もう一度求めても作り直さないが、求めるたびに false を返す。
        bool EnsureGlyphs(std::span<const char32_t> codepoints);

        /// @brief アトラスに入れた字（無ければ nullptr。EnsureGlyphs で入れる）。
        [[nodiscard]] const GlyphInfo* FindGlyph(char32_t codepoint) const;

        /// @brief ページのテクスチャ（借用）。
        /// @param page ページの番号（GetPageCount より小さいこと。GlyphInfo::m_page を渡す。外はアサートして nullptr）
        [[nodiscard]] const Texture* GetPageTexture(std::size_t page) const;
        [[nodiscard]] std::size_t GetPageCount() const { return m_pages.size(); }
        /// @brief アトラスに入れた字の数（空白の字と、画素の無い字も数える）。
        [[nodiscard]] std::size_t GetGlyphCount() const { return m_glyphs.size(); }

        [[nodiscard]] const FontLineMetrics& GetLineMetrics() const;
        [[nodiscard]] const std::wstring& GetFamilyName() const;
        [[nodiscard]] FontWeight GetWeight() const;
        [[nodiscard]] const FontAtlasSettings& GetAtlasSettings() const { return m_settings; }

        /// @brief デバイスを手放す（AssetManager::Finalize が、まだ使われている Font に呼ぶ）。作ったページは、そのまま描ける。
        void DetachDevice() { m_device = nullptr; }

    private:
        /// @brief SDF の画素の四角を置く場所を、今のページの棚に決める（入らなければ新しい棚、満ちたら新しいページ）。
        /// @return 置けたら true（outPage、outX、outY）。ページを作れないか、空のページにも入らない大きさなら false
        [[nodiscard]] bool TryAllocate(std::uint32_t width, std::uint32_t height, std::uint32_t& outPage, std::uint32_t& outX, std::uint32_t& outY);

        /// @brief 新しいページを作って足す。
        /// @return 作れたら true（作れなければ Texture が Error を出す）
        [[nodiscard]] bool TryAddPage();

        /// @brief 1 つの字を作って表に入れる（EnsureGlyphs の中身）。
        /// @return 画素つきか、空白の字として入れたら true。送りの幅だけの字にしたら false
        bool AddGlyph(char32_t codepoint);

        GraphicsDevice* m_device = nullptr; ///< 借用（DX11-RES-004。DetachDevice で nullptr）
        std::unique_ptr<FontFace> m_face;
        FontAtlasSettings m_settings;
        std::vector<std::unique_ptr<Texture>> m_pages; ///< ページを足しても、渡した const Texture* は動かない
        std::unordered_map<char32_t, GlyphInfo> m_glyphs;
        std::unordered_set<char32_t> m_failedCodepoints; ///< 送りの幅だけの字にした（作れなかった）字
        std::uint32_t m_shelfX = 0;                      ///< 今のページの今の棚の、次に置く左
        std::uint32_t m_shelfY = 0;                      ///< 今の棚の上
        std::uint32_t m_shelfHeight = 0;                 ///< 今の棚の高さ（棚に置いた字のいちばん高い物）
        bool m_hasReportedDetachedDevice = false;        ///< DetachDevice の後の Error を出したか（Font ごとに 1 回）
    };
} // namespace Engine
