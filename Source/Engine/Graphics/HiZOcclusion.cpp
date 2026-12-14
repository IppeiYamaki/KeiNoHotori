#include "Engine/Graphics/HiZOcclusion.h"

#include <algorithm>
#include <cmath>

namespace Engine {
    namespace {
        /// @brief 射影が「対称な左手系の透視投影」かを見るときの、0 とみなす値の幅。
        constexpr float kProjectionTolerance = 1.0e-6f;

        [[nodiscard]] bool IsFiniteMatrix(const Matrix& matrix) {
            for (int row = 0; row < 4; ++row) {
                for (int column = 0; column < 4; ++column) {
                    if (!std::isfinite(matrix.Get(row, column))) {
                        return false;
                    }
                }
            }
            return true;
        }

        [[nodiscard]] bool IsNearlyZero(float value) { return std::fabs(value) <= kProjectionTolerance; }
    } // namespace

    std::uint32_t ComputeHiZMipCount(std::uint32_t baseWidth, std::uint32_t baseHeight) {
        if (baseWidth == 0 || baseHeight == 0) {
            return 0;
        }
        std::uint32_t size = std::max(baseWidth, baseHeight);
        std::uint32_t count = 1;
        while (size > 1) {
            size /= 2;
            ++count;
        }
        return count <= kHiZMaxMipCount ? count : 0;
    }

    std::optional<HiZTestParams> TryMakeHiZTestParams(const Matrix& view, const Matrix& projection, std::uint32_t screenWidth, std::uint32_t screenHeight,
        std::uint32_t mipCount) {
        if (screenWidth == 0 || screenHeight == 0 || mipCount == 0 ||
            mipCount != ComputeHiZMipCount(ComputeHiZBaseSize(screenWidth), ComputeHiZBaseSize(screenHeight)) || !IsFiniteMatrix(view) || !IsFiniteMatrix(projection)) {
            return std::nullopt;
        }
        // 対称な左手系の透視投影（PerspectiveFovLH）の形: (0,0) と (1,1) が正、(2,3) が 1、(3,3) が 0、ほかの x・y をずらす値が 0
        const float scaleX = projection.Get(0, 0);
        const float scaleY = projection.Get(1, 1);
        const float depthScale = projection.Get(2, 2);
        const float depthOffset = projection.Get(3, 2);
        if (!(scaleX > 0.0f) || !(scaleY > 0.0f) || std::fabs(projection.Get(2, 3) - 1.0f) > kProjectionTolerance || !IsNearlyZero(projection.Get(3, 3)) ||
            !IsNearlyZero(projection.Get(0, 1)) || !IsNearlyZero(projection.Get(0, 2)) || !IsNearlyZero(projection.Get(0, 3)) || !IsNearlyZero(projection.Get(1, 0)) ||
            !IsNearlyZero(projection.Get(1, 2)) || !IsNearlyZero(projection.Get(1, 3)) || !IsNearlyZero(projection.Get(2, 0)) || !IsNearlyZero(projection.Get(2, 1)) ||
            !IsNearlyZero(projection.Get(3, 0)) || !IsNearlyZero(projection.Get(3, 1)) || !(depthScale > 0.0f) || !(depthOffset < 0.0f)) {
            return std::nullopt;
        }
        HiZTestParams params;
        params.m_view = view;
        params.m_projectionScaleX = scaleX;
        params.m_projectionScaleY = scaleY;
        params.m_depthScale = depthScale;
        params.m_depthOffset = depthOffset;
        params.m_nearZ = -depthOffset / depthScale; // 深度 = depthScale + depthOffset ÷ z が 0 になる z
        params.m_screenWidth = screenWidth;
        params.m_screenHeight = screenHeight;
        params.m_mipCount = mipCount;
        return params;
    }

    HiZSphereFootprint ComputeHiZSphereFootprint(const HiZTestParams& params, const Vector3& center, float radius) {
        HiZSphereFootprint footprint;
        const Vector3 c = params.m_view.TransformPoint(center);
        if (!std::isfinite(c.x) || !std::isfinite(c.y) || !std::isfinite(c.z) || !std::isfinite(radius) || radius < 0.0f || params.m_mipCount == 0) {
            return footprint;
        }
        // 1. 近い面にかかる球は試さない
        if (c.z - radius < params.m_nearZ) {
            return footprint;
        }
        // 2. 球を投影した円に外接する四角（ビューの x ÷ z と y ÷ z の範囲。原点から球に引いた接線の傾き）
        const float czr2 = c.z * c.z - radius * radius;
        const float vx = std::sqrt(c.x * c.x + czr2);
        const float minX = (vx * c.x - c.z * radius) / (vx * c.z + c.x * radius);
        const float maxX = (vx * c.x + c.z * radius) / (vx * c.z - c.x * radius);
        const float vy = std::sqrt(c.y * c.y + czr2);
        const float minY = (vy * c.y - c.z * radius) / (vy * c.z + c.y * radius);
        const float maxY = (vy * c.y + c.z * radius) / (vy * c.z - c.y * radius);
        // 画面の UV（u は右へ、v は下へ増える）
        const float minU = 0.5f + 0.5f * minX * params.m_projectionScaleX;
        const float maxU = 0.5f + 0.5f * maxX * params.m_projectionScaleX;
        const float minV = 0.5f - 0.5f * maxY * params.m_projectionScaleY;
        const float maxV = 0.5f - 0.5f * minY * params.m_projectionScaleY;
        if (!(minU >= 0.0f) || !(minV >= 0.0f) || !(maxU <= 1.0f) || !(maxV <= 1.0f) || !(minU <= maxU) || !(minV <= maxV)) {
            return footprint;
        }
        // 3. 四角が段 0 の画素で 1 以下に収まる段（段 k の画素の座標は UV × 画面 ÷ 2^(k+1)）
        const float halfWidth = static_cast<float>(params.m_screenWidth) * 0.5f;
        const float halfHeight = static_cast<float>(params.m_screenHeight) * 0.5f;
        const float size = std::max((maxU - minU) * halfWidth, (maxV - minV) * halfHeight);
        const std::uint32_t mip = size <= 1.0f ? 0u : static_cast<std::uint32_t>(std::ceil(std::log2(size)));
        if (mip >= params.m_mipCount) {
            return footprint;
        }
        const float scale = std::ldexp(1.0f, -static_cast<int>(mip));
        const std::uint32_t x0 = static_cast<std::uint32_t>(minU * halfWidth * scale);
        const std::uint32_t x1 = static_cast<std::uint32_t>(maxU * halfWidth * scale);
        const std::uint32_t y0 = static_cast<std::uint32_t>(minV * halfHeight * scale);
        const std::uint32_t y1 = static_cast<std::uint32_t>(maxV * halfHeight * scale);
        if (x1 > x0 + 1 || y1 > y0 + 1) {
            return footprint; // 丸めで 3 画素にまたがった（見えている扱い）
        }
        footprint.m_isTestable = true;
        footprint.m_nearestDepth = params.m_depthScale + params.m_depthOffset / (c.z - radius);
        footprint.m_mip = mip;
        footprint.m_x0 = x0;
        footprint.m_x1 = x1;
        footprint.m_y0 = y0;
        footprint.m_y1 = y1;
        return footprint;
    }

    float HiZCpuPyramid::Load(std::uint32_t mip, std::uint32_t x, std::uint32_t y) const {
        if (mip >= m_mips.size()) {
            return kHiZFarDepth;
        }
        const std::uint32_t width = ComputeHiZMipSize(m_baseWidth, mip);
        const std::uint32_t height = ComputeHiZMipSize(m_baseHeight, mip);
        if (x >= width || y >= height) {
            return kHiZFarDepth;
        }
        return m_mips[mip][static_cast<std::size_t>(y) * width + x];
    }

    std::optional<HiZCpuPyramid> TryBuildHiZCpuPyramid(std::span<const float> depth, std::uint32_t width, std::uint32_t height, std::uint32_t sampleCount) {
        if (width == 0 || height == 0 || sampleCount == 0 || depth.size() != static_cast<std::size_t>(width) * height * sampleCount) {
            return std::nullopt;
        }
        HiZCpuPyramid pyramid;
        pyramid.m_baseWidth = ComputeHiZBaseSize(width);
        pyramid.m_baseHeight = ComputeHiZBaseSize(height);
        const std::uint32_t mipCount = ComputeHiZMipCount(pyramid.m_baseWidth, pyramid.m_baseHeight);
        if (mipCount == 0) {
            return std::nullopt;
        }
        pyramid.m_mips.resize(mipCount);
        // 段 0: 画面の 2 × 2 の画素の全部のサンプルの最大（画面の外は遠い値）
        std::vector<float>& base = pyramid.m_mips[0];
        base.assign(static_cast<std::size_t>(pyramid.m_baseWidth) * pyramid.m_baseHeight, kHiZFarDepth);
        for (std::uint32_t y = 0; y < pyramid.m_baseHeight; ++y) {
            for (std::uint32_t x = 0; x < pyramid.m_baseWidth; ++x) {
                float farthest = 0.0f;
                for (std::uint32_t dy = 0; dy < 2; ++dy) {
                    for (std::uint32_t dx = 0; dx < 2; ++dx) {
                        const std::uint32_t px = x * 2 + dx;
                        const std::uint32_t py = y * 2 + dy;
                        if (px >= width || py >= height) {
                            farthest = std::max(farthest, kHiZFarDepth);
                            continue;
                        }
                        const std::size_t pixel = (static_cast<std::size_t>(py) * width + px) * sampleCount;
                        for (std::uint32_t sample = 0; sample < sampleCount; ++sample) {
                            farthest = std::max(farthest, depth[pixel + sample]);
                        }
                    }
                }
                base[static_cast<std::size_t>(y) * pyramid.m_baseWidth + x] = farthest;
            }
        }
        // 段 1 から: 前の段の 2 × 2 の最大
        for (std::uint32_t mip = 1; mip < mipCount; ++mip) {
            const std::uint32_t mipWidth = ComputeHiZMipSize(pyramid.m_baseWidth, mip);
            const std::uint32_t mipHeight = ComputeHiZMipSize(pyramid.m_baseHeight, mip);
            std::vector<float>& values = pyramid.m_mips[mip];
            values.resize(static_cast<std::size_t>(mipWidth) * mipHeight);
            for (std::uint32_t y = 0; y < mipHeight; ++y) {
                for (std::uint32_t x = 0; x < mipWidth; ++x) {
                    const float a = pyramid.Load(mip - 1, x * 2, y * 2);
                    const float b = pyramid.Load(mip - 1, x * 2 + 1, y * 2);
                    const float c = pyramid.Load(mip - 1, x * 2, y * 2 + 1);
                    const float d = pyramid.Load(mip - 1, x * 2 + 1, y * 2 + 1);
                    values[static_cast<std::size_t>(y) * mipWidth + x] = std::max(std::max(a, b), std::max(c, d));
                }
            }
        }
        return pyramid;
    }

    bool IsSphereOccludedByHiZ(const HiZTestParams& params, const HiZCpuPyramid& pyramid, const Vector3& center, float radius) {
        const HiZSphereFootprint footprint = ComputeHiZSphereFootprint(params, center, radius);
        if (!footprint.m_isTestable) {
            return false;
        }
        const float farthest = std::max(std::max(pyramid.Load(footprint.m_mip, footprint.m_x0, footprint.m_y0), pyramid.Load(footprint.m_mip, footprint.m_x1, footprint.m_y0)),
            std::max(pyramid.Load(footprint.m_mip, footprint.m_x0, footprint.m_y1), pyramid.Load(footprint.m_mip, footprint.m_x1, footprint.m_y1)));
        return footprint.m_nearestDepth - kHiZDepthBias > farthest;
    }
} // namespace Engine
