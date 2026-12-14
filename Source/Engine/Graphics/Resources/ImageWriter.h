#pragma once

#include <cstddef>
#include <filesystem>
#include <vector>

#include <wrl/client.h>

struct IWICImagingFactory;

namespace Engine {
    struct ImageData;
    struct HdrImageData;

    /// @brief 線形の RGB の float の画像を、PFM（Portable Float Map。カラーの "PF"、小さい方から並べるエンディアン）のバイト列にする（パストレースの確かめの口。PT0）。
    /// @param image 画像（m_pixels は m_width × m_height × 3。上の行から）
    /// @return 頭（"PF\n<幅> <高さ>\n-1\n"）と、下の行から上の行へ並べた float の RGB。大きさが合わなければ空
    /// @note  値は変えずに書く（NaN と Inf もそのまま）。
    [[nodiscard]] std::vector<std::byte> EncodePfm(const HdrImageData& image);

    /// @brief image を path に PFM で書く（EncodePfm の中身。同じ名前のファイルがあれば上書きする。親のフォルダは呼ぶ側が作る）。
    /// @return 書けたら true。大きさが合わないか、書けなければ Error を 1 行出して false（書きかけのファイルは消す）
    [[nodiscard]] bool WritePfm(const std::filesystem::path& path, const HdrImageData& image);

    /// @brief Windows の WIC で、RGBA8 の画像を PNG のファイルに書く（Application がスクリーンショットに使う）。
    /// @note  PNG は 24bppBGR（アルファは捨てる）。gAMA と sRGB のチャンクは WIC の既定のまま（ImageWriter.cpp の WritePng の注釈）。
    ///        COM の初期化が要る（ComApartment）。Release にも置く（FW12-DBG-001）。
    class ImageWriter final {
    public:
        ImageWriter();
        ~ImageWriter(); // ComPtr<IWICImagingFactory> を前方宣言のまま持つので、.cpp で定義する
        ImageWriter(const ImageWriter&) = delete;
        ImageWriter& operator=(const ImageWriter&) = delete;

        /// @brief WIC のファクトリを作る。作成済みなら何もせず true。
        /// @return 作れたら true。COM を初期化していなければ Error（CoInitializeEx が要ることを書く）を出して false（ImageLoader と同じ）
        [[nodiscard]] bool Initialize();

        /// @brief ファクトリを手放す。何度呼んでもよい。
        void Finalize();

        /// @brief image を path に PNG で書く。同じ名前のファイルがあれば上書きする（親のフォルダは呼ぶ側が作る）。
        /// @param path  書くファイル
        /// @param image 書く画像（RGBA8。m_pixels は m_width × m_height × 4 バイト）
        /// @return 書けたら true。書けなければ Error を 1 行出し（WIC の API の名前、HRESULT、UTF-8 のパス）、書きかけのファイルを消して false
        [[nodiscard]] bool WritePng(const std::filesystem::path& path, const ImageData& image) const;

    private:
        Microsoft::WRL::ComPtr<IWICImagingFactory> m_factory;
    };
} // namespace Engine
