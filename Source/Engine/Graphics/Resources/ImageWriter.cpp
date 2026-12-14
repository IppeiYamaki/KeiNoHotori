#include "Engine/Graphics/Resources/ImageWriter.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include <Windows.h>
#include <wincodec.h>

#include "Engine/Graphics/Resources/ImageData.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief WIC の失敗のログの文（ImageLoader と同じ形: API の名前、HRESULT、UTF-8 のパス）。
        [[nodiscard]] std::string FormatWicFailure(std::string_view api, HRESULT result, const std::filesystem::path& path) {
            return std::format("failed: {} (hr=0x{:08X}, {}).", api, static_cast<unsigned int>(result), PathToUtf8(path));
        }

        /// @brief 書き終える前に抜けたら、stream を手放してから書きかけのファイルを消す。
        class DeleteFileOnFailure final {
        public:
            DeleteFileOnFailure(Microsoft::WRL::ComPtr<IWICStream>& stream, const std::filesystem::path& path) : m_stream(stream), m_path(path) {}
            ~DeleteFileOnFailure() {
                if (m_isArmed) {
                    m_stream.Reset(); // ファイルを開いたままでは消せない
                    ::DeleteFileW(m_path.c_str());
                }
            }
            DeleteFileOnFailure(const DeleteFileOnFailure&) = delete;
            DeleteFileOnFailure& operator=(const DeleteFileOnFailure&) = delete;

            /// @brief 書き終えたので、消さない。
            void Disarm() { m_isArmed = false; }

        private:
            Microsoft::WRL::ComPtr<IWICStream>& m_stream;
            const std::filesystem::path& m_path;
            bool m_isArmed = true;
        };
    } // namespace

    ImageWriter::ImageWriter() = default;

    ImageWriter::~ImageWriter() { Finalize(); }

    bool ImageWriter::Initialize() {
        if (m_factory) {
            return true;
        }
        const HRESULT result = ::CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(m_factory.GetAddressOf()));
        if (FAILED(result)) {
            // COM を初期化していないスレッドでは CO_E_NOTINITIALIZED になる（ImageLoader と同じ）
            const std::string_view hint = result == CO_E_NOTINITIALIZED ? " COM is not initialized on this thread; call CoInitializeEx first (ComApartment)." : "";
            ENGINE_LOG_ERROR(std::format("failed: CoCreateInstance for the WIC imaging factory (hr=0x{:08X}).{}", static_cast<unsigned int>(result), hint));
            Finalize();
            return false;
        }
        return true;
    }

    void ImageWriter::Finalize() { m_factory.Reset(); }

    std::vector<std::byte> EncodePfm(const HdrImageData& image) {
        const std::size_t pixelCount = static_cast<std::size_t>(image.m_width) * image.m_height;
        if (image.m_width == 0 || image.m_height == 0 || image.m_pixels.size() != pixelCount * 3) {
            return {};
        }
        // 頭: 種類（PF はカラー）、幅と高さ、尺度（負の値は小さい方から並べるエンディアン。x64 の float のまま書ける）
        const std::string header = std::format("PF\n{} {}\n-1\n", image.m_width, image.m_height);
        const std::size_t rowBytes = static_cast<std::size_t>(image.m_width) * 3 * sizeof(float);
        std::vector<std::byte> bytes(header.size() + rowBytes * image.m_height);
        std::memcpy(bytes.data(), header.data(), header.size());
        // PFM の行は下から上へ並べる（image は上の行から）
        for (std::uint32_t row = 0; row < image.m_height; ++row) {
            const float* const source = image.m_pixels.data() + static_cast<std::size_t>(image.m_height - 1 - row) * image.m_width * 3;
            std::memcpy(bytes.data() + header.size() + rowBytes * row, source, rowBytes);
        }
        return bytes;
    }

    bool WritePfm(const std::filesystem::path& path, const HdrImageData& image) {
        const std::vector<std::byte> bytes = EncodePfm(image);
        if (bytes.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the float image for the PFM file has an invalid size ({} x {}, {} values, {}).", image.m_width, image.m_height,
                image.m_pixels.size(), PathToUtf8(path)));
            return false;
        }
        {
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            if (file) {
                file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            }
            if (file && file.flush()) {
                return true;
            }
        }
        std::error_code error;
        std::filesystem::remove(path, error); // 書きかけのファイルを消す（消せなくても、Error は 1 行だけ）
        ENGINE_LOG_ERROR(std::format("failed: cannot write the PFM file ({}).", PathToUtf8(path)));
        return false;
    }

    bool ImageWriter::WritePng(const std::filesystem::path& path, const ImageData& image) const {
        if (!m_factory) {
            ENGINE_LOG_ERROR(std::format("The image is not written because the WIC imaging factory is not created ({}).", PathToUtf8(path)));
            return false;
        }
        const std::uint64_t pixelCount = static_cast<std::uint64_t>(image.m_width) * image.m_height;
        if (pixelCount == 0 || image.m_pixels.size() != pixelCount * 4) {
            ENGINE_LOG_ERROR(std::format("The image is not written because its size is invalid ({} x {}, {} bytes, {}).", image.m_width, image.m_height, image.m_pixels.size(), PathToUtf8(path)));
            return false;
        }
        // WIC の口は大きさを UINT で受けるので、BGR の全体が 4 GiB を超える画像は断る
        const std::uint64_t stride = static_cast<std::uint64_t>(image.m_width) * 3;
        const std::uint64_t byteCount = stride * image.m_height;
        if (byteCount > std::numeric_limits<UINT>::max()) {
            ENGINE_LOG_ERROR(std::format("The image is not written because it is larger than 4 GiB ({} x {}, {}).", image.m_width, image.m_height, PathToUtf8(path)));
            return false;
        }

        Microsoft::WRL::ComPtr<IWICStream> stream;
        HRESULT result = m_factory->CreateStream(stream.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICImagingFactory::CreateStream", result, path));
            return false;
        }
        result = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICStream::InitializeFromFilename", result, path));
            return false;
        }
        // ここから先で失敗したら、書きかけのファイルを消す
        DeleteFileOnFailure cleanup(stream, path);

        Microsoft::WRL::ComPtr<IWICBitmapEncoder> encoder;
        result = m_factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICImagingFactory::CreateEncoder", result, path));
            return false;
        }
        result = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICBitmapEncoder::Initialize", result, path));
            return false;
        }
        Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
        Microsoft::WRL::ComPtr<IPropertyBag2> properties;
        result = encoder->CreateNewFrame(frame.GetAddressOf(), properties.GetAddressOf());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICBitmapEncoder::CreateNewFrame", result, path));
            return false;
        }
        result = frame->Initialize(properties.Get());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICBitmapFrameEncode::Initialize", result, path));
            return false;
        }
        result = frame->SetSize(image.m_width, image.m_height);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICBitmapFrameEncode::SetSize", result, path));
            return false;
        }
        // 24bppBGR（アルファを捨てる。スクリーンショットにアルファは要らず、裏のバッファの A は 255 とは限らないため）。
        // WIC が別の形式に変えたら、手で詰めた画素と合わないので書かない
        WICPixelFormatGUID pixelFormat = GUID_WICPixelFormat24bppBGR;
        result = frame->SetPixelFormat(&pixelFormat);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICBitmapFrameEncode::SetPixelFormat", result, path));
            return false;
        }
        if (pixelFormat != GUID_WICPixelFormat24bppBGR) {
            ENGINE_LOG_ERROR(std::format("The image is not written because the PNG encoder does not accept 24bppBGR ({}).", PathToUtf8(path)));
            return false;
        }
        // gAMA と sRGB のチャンクは WIC の既定のままにする。sRGB でない UNORM の絵に gAMA 1.0 を書く形もあるが、FW の色はガンマのまま
        // （線形の色ではない）なので、gAMA 1.0 を書くと、sRGB として読むビューアで白っぽく見える

        // RGBA を BGR に詰め直す（FormatConverter を使わずに手で詰めるのは、LT の絵を撮る道具と同じ書き方にして、絵の比べの原因を減らすため）
        std::vector<std::uint8_t> bgr(static_cast<std::size_t>(byteCount));
        for (std::size_t i = 0; i < static_cast<std::size_t>(pixelCount); ++i) {
            bgr[i * 3 + 0] = image.m_pixels[i * 4 + 2];
            bgr[i * 3 + 1] = image.m_pixels[i * 4 + 1];
            bgr[i * 3 + 2] = image.m_pixels[i * 4 + 0];
        }
        result = frame->WritePixels(image.m_height, static_cast<UINT>(stride), static_cast<UINT>(byteCount), bgr.data());
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICBitmapFrameEncode::WritePixels", result, path));
            return false;
        }
        result = frame->Commit();
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICBitmapFrameEncode::Commit", result, path));
            return false;
        }
        result = encoder->Commit();
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(FormatWicFailure("IWICBitmapEncoder::Commit", result, path));
            return false;
        }
        cleanup.Disarm();
        return true;
    }
} // namespace Engine
