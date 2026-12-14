#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// D3D12 の型を含まない（CPU の段。8e の裏読みの働き手と Tests12 も使う）
namespace Engine {
    /// @brief テクスチャの 1 辺の上限（D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION と同じ 16384。Texture.cpp が static_assert で確かめる）。
    inline constexpr std::uint32_t kMaxTextureDimension = 16384;

    /// @brief テクスチャの画素の意味（色の空間。9e1）。
    /// @note  Color の Texture は、資源を R8G8B8A8_TYPELESS で作り、SRV を 2 つ持つ（場面の物が読む sRGB の形式 = 読むと線形の値と、見た目の値のまま読む UNORM。
    ///        Texture::GetSrvIndex と GetDisplaySrvIndex）。ミップは光の量（線形の値）で平均する。Data の Texture は UNORM の SRV 1 つで、ミップは値のまま平均する。
    enum class TextureColorSpace : std::uint8_t {
        Color, ///< 色（基本色、発光、粒、UI、トゥーン、スフィア。画素は見た目の色 = sRGB の値）
        Data,  ///< データ（法線、金属と粗さ、遮蔽、字の SDF。画素の値そのものに意味がある）
    };

    /// @brief TextureColorSpace の数（AssetManager のキャッシュが、色の空間ごとに Texture を持つ）。
    inline constexpr std::size_t kTextureColorSpaceCount = 2;

    /// @brief AssetManager::LoadTexture と裏読みの頼み（AssetRequest）の、色の空間の既定（9e1a の ③ から Color。モデルの材質のテクスチャも、この色の空間で読む）。
    inline constexpr TextureColorSpace kDefaultTextureColorSpace = TextureColorSpace::Color;

    /// @brief CPU で作り終えた RGBA8 のテクスチャの中身（ミップの全部の段と、透ける画素の印）。TryPrepareTextureData が作り、Texture::Create(device, data, name) が
    ///        既定のヒープに写す（8e の ①。読み込みを CPU の段と GPU の段に分けた）。
    /// @note  GPU に触れない値なので、どのスレッドで作って渡してもよい（8e の裏読みの働き手が作り、主のスレッドが Texture にする）。
    struct TextureData final {
        std::uint32_t m_width = 0;                                ///< 0 段の幅（1〜kMaxTextureDimension）
        std::uint32_t m_height = 0;                               ///< 0 段の高さ（1〜kMaxTextureDimension）
        std::vector<std::vector<std::uint8_t>> m_levels;          ///< ミップの段（0 段から 1×1 まで。作らなければ 0 段だけ）。段 i は max(1, 幅 >> i) × max(1, 高さ >> i) × 4 バイト
                                                                  ///< （RGBA の順に 1 画素 4 バイト。上の行から、行の間に隙間なし）
        bool m_hasTransparentPixels = false;                      ///< 0 段に A が 255 でない画素が 1 つでもあるか（LoadModel が AlphaMode を選ぶのに使う）
        TextureColorSpace m_colorSpace = TextureColorSpace::Data; ///< 色の空間（ミップの平均の仕方と、Texture の資源と SRV の形式を決める。9e1）
    };

    /// @brief RGBA8 の画素から、ミップの段と透ける画素の印を作る（CPU の段。D3D12 に触れない。どのスレッドから呼んでもよい）。
    /// @param width           0 段の幅（1〜kMaxTextureDimension）
    /// @param height          0 段の高さ（1〜kMaxTextureDimension）
    /// @param rgba8Pixels     0 段の画素（width × height × 4 バイト。受け取って、写さずに 0 段にする）
    /// @param shouldBuildMips true なら 1×1 までのミップを作る（BuildRgba8MipLevels）。false なら 0 段だけ
    /// @param colorSpace      色の空間（ミップの平均の仕方。TextureData::m_colorSpace に入る）
    /// @return 大きさが範囲の外か、画素の数が大きさと合わなければ Error を出して std::nullopt（Texture::Create と同じ文）
    [[nodiscard]] std::optional<TextureData> TryPrepareTextureData(std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t> rgba8Pixels, bool shouldBuildMips,
        TextureColorSpace colorSpace = TextureColorSpace::Data);

    /// @brief 幅と高さがテクスチャにできる大きさか（1〜kMaxTextureDimension）。
    /// @param width  幅
    /// @param height 高さ
    /// @return できなければ Error を出して false
    [[nodiscard]] bool CheckTextureSize(std::uint32_t width, std::uint32_t height);

    /// @brief RGBA8 の画素の数が大きさと合うか（width × height × 4 バイト。64 ビットで計算する）。
    /// @param width     幅
    /// @param height    高さ
    /// @param byteCount 画素のバイト数
    /// @return 合わなければ Error を出して false
    [[nodiscard]] bool CheckRgba8PixelCount(std::uint32_t width, std::uint32_t height, std::size_t byteCount);

    /// @brief RGBA8 の 0 段から、1 段目から 1×1 までのミップの段を作る（2×2 の箱フィルタ。辺が奇数なら、はみ出す画素は端を詰める（min(2x + 1, 幅 − 1)）。
    ///        辺が 1 なら、その辺は 1 のまま）。
    /// @param width      0 段の幅（1 以上。呼ぶ側が確かめてある）
    /// @param height     0 段の高さ（1 以上）
    /// @param level0     0 段の画素（width × height × 4 バイト）
    /// @param colorSpace Data なら UNORM の値のまま平均する（D3D11 の GenerateMips と同じ）。Color なら RGB を sRGB の式で光の量に直して平均し、sRGB の値に戻して
    ///                   四捨五入する（白と黒の半々は 188。値のまま平均すると 128 で、遠くの模様が暗くなる。9e1）。A はどちらも値のまま平均する
    /// @return 1 段目からの段（段の数は floor(log2(max(幅, 高さ)))。0 段が 1×1 なら空）
    [[nodiscard]] std::vector<std::vector<std::uint8_t>> BuildRgba8MipLevels(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> level0,
        TextureColorSpace colorSpace = TextureColorSpace::Data);

    /// @brief A（1 画素の 4 バイト目）が 255 でない画素が 1 つでもあるか（見つけたら止める）。
    /// @param rgba8Pixels RGBA の順に 1 画素 4 バイト
    [[nodiscard]] bool HasAnyTransparentPixel(std::span<const std::uint8_t> rgba8Pixels);
} // namespace Engine
