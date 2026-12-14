#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

#include <wrl/client.h>

#include "Engine/Graphics/Resources/ImageData.h"

struct IWICImagingFactory;

namespace Engine {
    /// @brief Windows の WIC で画像のファイル（とメモリの画像のバイト）を読み、RGBA8 にする（AssetManager の中で使う）。
    /// @note  WIC が読める形式（PNG、JPEG、BMP、GIF の 1 枚目、TIFF、WebP など）を読む。COM の初期化が要る（ComApartment）。
    class ImageLoader final {
    public:
        ImageLoader();
        ~ImageLoader(); // ComPtr<IWICImagingFactory> を前方宣言のまま持つので、.cpp で定義する
        ImageLoader(const ImageLoader&) = delete;
        ImageLoader& operator=(const ImageLoader&) = delete;

        /// @brief WIC のファクトリを作る。作成済みなら何もせず true。
        /// @return 作れたら true。COM を初期化していなければ Error（CoInitializeEx が要ることを書く）を出して false
        [[nodiscard]] bool Initialize();

        /// @brief ファクトリを手放す。何度呼んでもよい。
        void Finalize();

        /// @brief path の画像を読む。
        /// @param path 画像のファイル
        /// @return 読めなければ std::nullopt（Error に WIC の API の名前、HRESULT、UTF-8 のパスを出す）
        /// @note  1 辺が 16384（D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION）を超える画像と、大きさが 0 の画像は、画素を確保する前に断る。
        [[nodiscard]] std::optional<ImageData> TryLoad(const std::filesystem::path& path) const;

        /// @brief メモリにある画像のファイルのバイト（glTF の埋め込みの画像。PNG や JPEG）を読む（8f の ②）。
        /// @param bytes 画像のファイルのバイト（この関数の中で読み終える）
        /// @param name  Error の文に出す名前（「モデルのパス#images/番号」など）
        /// @return 読めなければ std::nullopt（Error に WIC の API の名前、HRESULT、name を出す。空のバイトと 4 GiB 以上のバイトも Error）
        /// @note  読み方と断る大きさは TryLoad と同じ（中身で形式を決める）。
        [[nodiscard]] std::optional<ImageData> TryLoadFromMemory(std::span<const std::uint8_t> bytes, const std::filesystem::path& name) const;

    private:
        Microsoft::WRL::ComPtr<IWICImagingFactory> m_factory;
    };
} // namespace Engine
