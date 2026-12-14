#include "Engine/Graphics/TextureData.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <utility>

#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/ColorSpace.h"

namespace Engine {
    namespace {
        constexpr std::size_t kRgba8BytesPerPixel = 4;
        constexpr std::size_t kAlphaOffset = 3;    ///< 1 画素の中のアルファの位置（R、G、B、A の順）
        constexpr std::uint8_t kOpaqueAlpha = 255; ///< 不透明のアルファ

        constexpr std::size_t kColorChannelCount = 3; ///< 色の空間で直す成分の数（RGB。A は値のまま）

        /// @brief sRGB の 8 ビットの値（0〜255）から、線形の値（光の量）への表（BuildRgba8MipLevels の Color の平均。画素ごとに pow を呼ばない。9e1）。
        [[nodiscard]] const std::array<float, 256>& GetSrgbToLinearTable() {
            static const std::array<float, 256> table = [] {
                std::array<float, 256> values{};
                for (std::size_t code = 0; code < values.size(); ++code) {
                    values[code] = GammaToLinear(static_cast<float>(code) / 255.0f);
                }
                return values;
            }();
            return table;
        }

        /// @brief 線形の値（0〜1）を、sRGB の 8 ビットの値にする（sRGB の式でガンマの値にしてから四捨五入）。
        [[nodiscard]] std::uint8_t LinearToSrgb8(float linear) { return static_cast<std::uint8_t>(std::lround(LinearToGamma(linear) * 255.0f)); }

        /// @brief RGBA8 の 1 段を、2×2 の箱フィルタで半分の大きさにする（BuildRgba8MipLevels の 1 段分。8e の ① で Texture.cpp から移した）。
        /// @param colorSpace Color なら RGB を光の量で平均する（9e1）。A と Data の RGB は値のまま
        [[nodiscard]] std::vector<std::uint8_t> DownsampleRgba8(std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::span<const std::uint8_t> sourcePixelSpan,
            TextureColorSpace colorSpace, std::uint32_t& outWidth, std::uint32_t& outHeight) {
            outWidth = std::max(1u, sourceWidth / 2);
            outHeight = std::max(1u, sourceHeight / 2);
            std::vector<std::uint8_t> result(static_cast<std::size_t>(outWidth) * outHeight * kRgba8BytesPerPixel);
            // Debug でも遅くしないように、span の添字でなく data() のポインタで読む（Debug の span の添字は、毎回範囲を確かめる）
            const std::uint8_t* const sourcePixels = sourcePixelSpan.data();
            const std::size_t sourceRowBytes = static_cast<std::size_t>(sourceWidth) * kRgba8BytesPerPixel;
            std::uint8_t* destination = result.data();
            const bool isColor = colorSpace == TextureColorSpace::Color;
            const float* const toLinear = GetSrgbToLinearTable().data();
            for (std::uint32_t y = 0; y < outHeight; ++y) {
                const std::size_t row0 = std::min(2 * y, sourceHeight - 1) * sourceRowBytes;
                const std::size_t row1 = std::min(2 * y + 1, sourceHeight - 1) * sourceRowBytes;
                for (std::uint32_t x = 0; x < outWidth; ++x) {
                    const std::size_t column0 = static_cast<std::size_t>(std::min(2 * x, sourceWidth - 1)) * kRgba8BytesPerPixel;
                    const std::size_t column1 = static_cast<std::size_t>(std::min(2 * x + 1, sourceWidth - 1)) * kRgba8BytesPerPixel;
                    for (std::size_t channel = 0; channel < kRgba8BytesPerPixel; ++channel) {
                        if (isColor && channel < kColorChannelCount) {
                            const float linearSum = toLinear[sourcePixels[row0 + column0 + channel]] + toLinear[sourcePixels[row0 + column1 + channel]] +
                                toLinear[sourcePixels[row1 + column0 + channel]] + toLinear[sourcePixels[row1 + column1 + channel]];
                            *destination++ = LinearToSrgb8(linearSum * 0.25f);
                            continue;
                        }
                        const std::uint32_t sum = sourcePixels[row0 + column0 + channel] + sourcePixels[row0 + column1 + channel] + sourcePixels[row1 + column0 + channel] + sourcePixels[row1 + column1 + channel];
                        *destination++ = static_cast<std::uint8_t>((sum + 2) / 4); // 四捨五入
                    }
                }
            }
            return result;
        }
    } // namespace

    bool CheckTextureSize(std::uint32_t width, std::uint32_t height) {
        if (width == 0 || height == 0 || width > kMaxTextureDimension || height > kMaxTextureDimension) {
            ENGINE_LOG_ERROR(std::format("failed: texture size must be 1 to {} per side ({} x {}).", kMaxTextureDimension, width, height));
            return false;
        }
        return true;
    }

    bool CheckRgba8PixelCount(std::uint32_t width, std::uint32_t height, std::size_t byteCount) {
        // 画素の数は 64 ビットで計算する
        const std::uint64_t expectedByteCount = static_cast<std::uint64_t>(width) * height * kRgba8BytesPerPixel;
        if (byteCount != expectedByteCount) {
            ENGINE_LOG_ERROR(std::format("failed: pixel data size does not match the texture size ({} bytes, expected {} bytes for {} x {}).", byteCount, expectedByteCount, width, height));
            return false;
        }
        return true;
    }

    std::vector<std::vector<std::uint8_t>> BuildRgba8MipLevels(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> level0, TextureColorSpace colorSpace) {
        std::vector<std::vector<std::uint8_t>> levels;
        std::uint32_t currentWidth = width;
        std::uint32_t currentHeight = height;
        std::span<const std::uint8_t> currentPixels = level0;
        // 1×1 まで（段の数は 0 段を含めて floor(log2(max(幅, 高さ))) + 1。16384 なら 15 段）
        while (currentWidth > 1 || currentHeight > 1) {
            std::uint32_t nextWidth = 0;
            std::uint32_t nextHeight = 0;
            levels.push_back(DownsampleRgba8(currentWidth, currentHeight, currentPixels, colorSpace, nextWidth, nextHeight));
            currentWidth = nextWidth;
            currentHeight = nextHeight;
            currentPixels = levels.back();
        }
        return levels;
    }

    bool HasAnyTransparentPixel(std::span<const std::uint8_t> rgba8Pixels) {
        // Debug でも遅くしないように、span の添字でなく data() のポインタで 4 バイトごとに見る
        const std::uint8_t* const bytes = rgba8Pixels.data();
        const std::size_t byteCount = rgba8Pixels.size();
        for (std::size_t offset = kAlphaOffset; offset < byteCount; offset += kRgba8BytesPerPixel) {
            if (bytes[offset] != kOpaqueAlpha) {
                return true;
            }
        }
        return false;
    }

    std::optional<TextureData> TryPrepareTextureData(std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t> rgba8Pixels, bool shouldBuildMips, TextureColorSpace colorSpace) {
        if (!CheckTextureSize(width, height) || !CheckRgba8PixelCount(width, height, rgba8Pixels.size())) {
            return std::nullopt;
        }
        TextureData data;
        data.m_width = width;
        data.m_height = height;
        data.m_hasTransparentPixels = HasAnyTransparentPixel(rgba8Pixels);
        data.m_colorSpace = colorSpace;
        std::vector<std::vector<std::uint8_t>> upperLevels = shouldBuildMips ? BuildRgba8MipLevels(width, height, rgba8Pixels, colorSpace) : std::vector<std::vector<std::uint8_t>>();
        data.m_levels.reserve(upperLevels.size() + 1);
        data.m_levels.push_back(std::move(rgba8Pixels));
        for (std::vector<std::uint8_t>& level : upperLevels) {
            data.m_levels.push_back(std::move(level));
        }
        return data;
    }
} // namespace Engine
