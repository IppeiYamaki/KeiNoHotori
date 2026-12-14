#include "Engine/Graphics/Resources/ImageLoader.h"

#include <cstddef>
#include <format>
#include <limits>
#include <string>
#include <string_view>

#include <d3d12.h>
#include <wincodec.h>

#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        constexpr std::uint32_t kBytesPerPixel = 4;

        /// @brief WIC の呼び出しが失敗したときのログの文（API の名前、HRESULT、UTF-8 のパスか名前。DX11-RES-008）。
        [[nodiscard]] std::string FormatWicFailure(std::string_view api, HRESULT result, std::string_view name) {
            return std::format("failed: {} (hr=0x{:08X}, {}).", api, static_cast<unsigned int>(result), name);
        }

        /// @brief デコーダーの 1 枚目を RGBA8 にする（TryLoad と TryLoadFromMemory が共有する。8f の ②）。
        /// @param factory  WIC のファクトリ
        /// @param decoder  画像のデコーダー
        /// @param name     Error の文に出す名前（UTF-8 のパスか名前）
        /// @param outError 読めないときの Error の文（ログは呼んだ側が出す。発生元を、Game の資産を読んだ口（TryLoad など）にするため）
        /// @return 読めなければ std::nullopt
        [[nodiscard]] std::optional<ImageData> TryDecodeFirstFrame(IWICImagingFactory& factory, IWICBitmapDecoder& decoder, std::string_view name, std::string& outError) {
            Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
            HRESULT result = decoder.GetFrame(0, frame.GetAddressOf());
            if (FAILED(result)) {
                outError = FormatWicFailure("IWICBitmapDecoder::GetFrame", result, name);
                return std::nullopt;
            }
            UINT width = 0;
            UINT height = 0;
            result = frame->GetSize(&width, &height);
            if (FAILED(result)) {
                outError = FormatWicFailure("IWICBitmapFrameDecode::GetSize", result, name);
                return std::nullopt;
            }
            // テクスチャにできない大きさは、画素を確保する前に断る（縮めない）
            if (width == 0 || height == 0 || width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
                outError = std::format("failed: image size must be 1 to {} per side ({} x {}, {}).", D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION, width, height, name);
                return std::nullopt;
            }

            // 元の形式（BGRA、RGB、グレー、パレット、16 ビットなど）によらず、RGBA8 にする
            Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
            result = factory.CreateFormatConverter(converter.GetAddressOf());
            if (FAILED(result)) {
                outError = FormatWicFailure("IWICImagingFactory::CreateFormatConverter", result, name);
                return std::nullopt;
            }
            result = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
            if (FAILED(result)) {
                outError = FormatWicFailure("IWICFormatConverter::Initialize", result, name);
                return std::nullopt;
            }

            // 1 辺が 16384 までなので、全体の大きさ（最大 1 GiB）は UINT に収まる
            ImageData image;
            image.m_width = width;
            image.m_height = height;
            image.m_pixels.resize(static_cast<std::size_t>(width) * height * kBytesPerPixel);
            result = converter->CopyPixels(nullptr, width * kBytesPerPixel, static_cast<UINT>(image.m_pixels.size()), image.m_pixels.data());
            if (FAILED(result)) {
                outError = FormatWicFailure("IWICFormatConverter::CopyPixels", result, name);
                return std::nullopt;
            }
            return image;
        }
    } // namespace

    ImageLoader::ImageLoader() = default;

    ImageLoader::~ImageLoader() { Finalize(); }

    bool ImageLoader::Initialize() {
        if (m_factory) {
            return true;
        }
        const HRESULT result = ::CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(m_factory.GetAddressOf()));
        if (FAILED(result)) {
            // COM を初期化していないスレッドでは CO_E_NOTINITIALIZED になる（D3D12 のデバイスを作った後でも同じ）
            const std::string_view hint = result == CO_E_NOTINITIALIZED ? " COM is not initialized on this thread; call CoInitializeEx first (ComApartment)." : "";
            ENGINE_LOG_ERROR(std::format("failed: CoCreateInstance for the WIC imaging factory (hr=0x{:08X}).{}", static_cast<unsigned int>(result), hint));
            Finalize();
            return false;
        }
        return true;
    }

    void ImageLoader::Finalize() { m_factory.Reset(); }

    std::optional<ImageData> ImageLoader::TryLoad(const std::filesystem::path& path) const {
        if (!m_factory) {
            ENGINE_LOG_ERROR("failed: ImageLoader is not initialized.");
            return std::nullopt;
        }
        const std::string name = PathToUtf8(path);

        // 読み方は拡張子ではなく中身で決まる（名前が .png で中身が JPEG のファイルも読める）
        Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
        const HRESULT result = m_factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICImagingFactory::CreateDecoderFromFilename", result, name));
            return std::nullopt;
        }
        std::string error;
        std::optional<ImageData> image = TryDecodeFirstFrame(*m_factory.Get(), *decoder.Get(), name, error);
        if (!image) {
            ENGINE_LOG_ERROR(error);
        }
        return image;
    }

    std::optional<ImageData> ImageLoader::TryLoadFromMemory(std::span<const std::uint8_t> bytes, const std::filesystem::path& name) const {
        if (!m_factory) {
            ENGINE_LOG_ERROR("failed: ImageLoader is not initialized.");
            return std::nullopt;
        }
        const std::string nameText = PathToUtf8(name);
        // IWICStream::InitializeFromMemory は大きさを DWORD で受ける
        if (bytes.empty() || bytes.size() > std::numeric_limits<DWORD>::max()) {
            ENGINE_LOG_ERROR(std::format("failed: the image data must be at least 1 byte and smaller than 4 GiB ({} bytes, {}).", bytes.size(), nameText));
            return std::nullopt;
        }
        Microsoft::WRL::ComPtr<IWICStream> stream;
        HRESULT result = m_factory->CreateStream(stream.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICImagingFactory::CreateStream", result, nameText));
            return std::nullopt;
        }
        // WIC はバイトを読むだけ（引数が const でないのは API の形。const を付け忘れた外部の API に渡すときの const_cast。CPP-LNG-002）。
        // ストリームとデコーダーは、この関数の中で使い終える（バイトより長く生きない）
        result = stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICStream::InitializeFromMemory", result, nameText));
            return std::nullopt;
        }
        // 読み方は中身で決まる（MIME の型は見ない）
        Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
        result = m_factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICImagingFactory::CreateDecoderFromStream", result, nameText));
            return std::nullopt;
        }
        std::string error;
        std::optional<ImageData> image = TryDecodeFirstFrame(*m_factory.Get(), *decoder.Get(), nameText, error);
        if (!image) {
            ENGINE_LOG_ERROR(error);
        }
        return image;
    }
} // namespace Engine
