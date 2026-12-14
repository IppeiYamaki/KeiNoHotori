#include "Engine/Graphics/Resources/SignedDistanceField.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        constexpr std::uint32_t kMaxSupersample = 16;
        /// 届かない所の二乗の距離（画素の数の二乗より十分大きく、足しても float があふれない値）
        constexpr float kFarSquaredDistance = 1.0e20f;

        /// @brief 1 次元の二乗の距離の変換。values[q] を、min over p of ((q − p)^2 + values[p]) にして distances に書く。
        /// @param values    元の値（0 か kFarSquaredDistance、または 1 回目の変換の結果）。count 個
        /// @param distances 結果（count 個）
        /// @param vertices  包絡の放物線の頂点の位置の作業用（count 個）
        /// @param bounds    包絡の境目の作業用（count + 1 個）
        /// @note  Debug でも遅くしないように、std::vector の添字でなくポインタで回す（Debug の添字は、毎回範囲を確かめる）。
        void DistanceTransform1D(const float* values, float* distances, int* vertices, float* bounds, int count) {
            int k = 0;
            vertices[0] = 0;
            bounds[0] = -std::numeric_limits<float>::infinity();
            bounds[1] = std::numeric_limits<float>::infinity();
            for (int q = 1; q < count; ++q) {
                // q の放物線と、頂点 vertex の放物線の交わる所の位置
                const float qValue = values[q] + static_cast<float>(q) * static_cast<float>(q);
                const auto intersect = [&](int vertex) {
                    return (qValue - (values[vertex] + static_cast<float>(vertex) * static_cast<float>(vertex))) / (2.0f * static_cast<float>(q - vertex));
                };
                // 交わる所が、包絡のいちばん右の放物線の範囲の左の端より左なら、その放物線は q の放物線に負けるので包絡から外す
                // （bounds[0] は −∞ なので、k は 0 より下にならない。値は有限なので、交わる所も有限）
                float intersection = intersect(vertices[k]);
                while (intersection <= bounds[k]) {
                    --k;
                    intersection = intersect(vertices[k]);
                }
                ++k;
                vertices[k] = q;
                bounds[k] = intersection;
                bounds[k + 1] = std::numeric_limits<float>::infinity();
            }
            k = 0;
            for (int q = 0; q < count; ++q) {
                while (bounds[k + 1] < static_cast<float>(q)) {
                    ++k;
                }
                const float offset = static_cast<float>(q - vertices[k]);
                distances[q] = offset * offset + values[vertices[k]];
            }
        }

        /// @brief mask の画素ごとに、isInside が target と同じ画素までの二乗の距離（画素の真ん中どうし）を求める。target の画素は 0。
        [[nodiscard]] std::vector<float> SquaredDistanceToTarget(std::span<const std::uint8_t> mask, int width, int height, bool target) {
            std::vector<float> grid(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
            const std::uint8_t* const maskBytes = mask.data();
            float* const gridValues = grid.data();
            for (std::size_t index = 0; index < grid.size(); ++index) {
                gridValues[index] = ((maskBytes[index] != 0) == target) ? 0.0f : kFarSquaredDistance;
            }
            const int maxCount = std::max(width, height);
            std::vector<float> line(static_cast<std::size_t>(maxCount));
            std::vector<float> result(static_cast<std::size_t>(maxCount));
            std::vector<int> vertices(static_cast<std::size_t>(maxCount));
            std::vector<float> bounds(static_cast<std::size_t>(maxCount) + 1);
            // 列ごと（縦）にかけてから、行ごと（横）にかける
            for (int x = 0; x < width; ++x) {
                for (int y = 0; y < height; ++y) {
                    line[static_cast<std::size_t>(y)] = gridValues[static_cast<std::size_t>(y) * width + x];
                }
                DistanceTransform1D(line.data(), result.data(), vertices.data(), bounds.data(), height);
                for (int y = 0; y < height; ++y) {
                    gridValues[static_cast<std::size_t>(y) * width + x] = result[static_cast<std::size_t>(y)];
                }
            }
            for (int y = 0; y < height; ++y) {
                float* const row = gridValues + static_cast<std::size_t>(y) * width;
                std::copy(row, row + width, line.data());
                DistanceTransform1D(line.data(), row, vertices.data(), bounds.data(), width);
            }
            return grid;
        }
    } // namespace

    SignedDistanceFieldImage BuildSignedDistanceField(std::span<const std::uint8_t> mask, std::uint32_t width, std::uint32_t height,
        std::uint32_t supersample, float spread) {
        const bool isSupersampleValid = supersample >= 1 && supersample <= kMaxSupersample;
        const std::uint32_t maxSide = static_cast<std::uint32_t>(std::numeric_limits<int>::max());
        const bool isSizeValid = width > 0 && height > 0 && width <= maxSide && height <= maxSide && isSupersampleValid && width % supersample == 0 &&
            height % supersample == 0;
        const bool isValid = isSizeValid && std::isfinite(spread) && spread > 0.0f && mask.size() == static_cast<std::uint64_t>(width) * height;
        if (!isValid) {
            ENGINE_ASSERT(false, "BuildSignedDistanceField arguments are invalid.");
            return {};
        }
        const int highWidth = static_cast<int>(width);
        const int highHeight = static_cast<int>(height);
        // 外の画素から中までと、中の画素から外までの、2 つの二乗の距離
        const std::vector<float> toInside = SquaredDistanceToTarget(mask, highWidth, highHeight, true);
        const std::vector<float> toOutside = SquaredDistanceToTarget(mask, highWidth, highHeight, false);

        SignedDistanceFieldImage image;
        image.m_width = width / supersample;
        image.m_height = height / supersample;
        image.m_pixels.resize(static_cast<std::size_t>(image.m_width) * image.m_height);
        const int step = static_cast<int>(supersample);
        const float highPerLow = static_cast<float>(supersample);
        for (std::uint32_t lowY = 0; lowY < image.m_height; ++lowY) {
            for (std::uint32_t lowX = 0; lowX < image.m_width; ++lowX) {
                // SDF の画素の真ん中に近い mask の画素で測る（supersample が偶数なら、真ん中の右下の画素）
                const std::size_t highX = static_cast<std::size_t>(lowX) * step + step / 2;
                const std::size_t highY = static_cast<std::size_t>(lowY) * step + step / 2;
                const std::size_t highIndex = highY * static_cast<std::size_t>(highWidth) + highX;
                const bool isInside = mask[highIndex] != 0;
                // 画素の真ん中どうしの距離から半画素を引くと、縁（2 つの画素の境目）までの距離になる
                const float highDistance = isInside ? (std::sqrt(toOutside[highIndex]) - 0.5f) : -(std::sqrt(toInside[highIndex]) - 0.5f);
                const float lowDistance = highDistance / highPerLow;
                const float value = std::clamp(0.5f + lowDistance / (2.0f * spread), 0.0f, 1.0f);
                image.m_pixels[static_cast<std::size_t>(lowY) * image.m_width + lowX] = static_cast<std::uint8_t>(std::lround(value * 255.0f));
            }
        }
        return image;
    }
} // namespace Engine
