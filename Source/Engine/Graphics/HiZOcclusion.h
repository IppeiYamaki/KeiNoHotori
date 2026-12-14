#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

// 深度の山（Hi-Z）で、囲む球が遮る物の後ろに隠れているかを試す式（DOD-2 の ⑦。D3D12 に触れない純粋な関数）。
// GPU の式（EngineAssets/Shaders/HiZ.hlsli の IsSphereOccludedByHiZ）と同じ決まりの CPU の写し（式の確かめと Tests12 用）。どちらかを変えたら、同じコミットで
// もう一方も直す。
// 山の決まり（Render/HiZPass が GPU で作る形と同じ）:
// 1. 深度は D24 で近い方が 0（LESS_EQUAL。逆の Z ではない）。山の値は「その範囲の一番遠い遮る物」（最大）。
// 2. 段 0 は画面の半分（切り上げ）を 2 の冪に広げた大きさ（D3D12 のミップの大きさの切り捨てと、2 × 2 の対応をそろえるため）。段 0 の画素 (i, j) は、画面の画素
//    (2i〜2i+1, 2j〜2j+1) の全部のサンプルの最大。画面の外の画素は遠い値（1）。
// 3. 段 k は段 k − 1 の 2 × 2 の最大（大きさはちょうど半分。1 より小さくしない）。1 × 1 まで作る。
// 試しの決まり（この順）:
// 1. 球の中心をビューへ写し、球が近い面にかかるか、値が有限でなければ、見えている扱い（試さない）。
// 2. 球を投影した円に外接する四角（画面の UV）を式で作り、画面の外にはみ出すなら、見えている扱い。
// 3. 四角が段 0 の画素で 1 以下に収まる一番細かい段を選び（段の数を超えたら見えている扱い）、四角が触れる 2 × 2 の画素の最大を読む。
// 4. 球の一番近い深度から余白（kHiZDepthBias）を引いた値が、その最大より遠ければ、隠れている。
namespace Engine {
    /// @brief 山の段の数の上限（段 0 の長い辺が 16384 画素まで）。
    inline constexpr std::uint32_t kHiZMaxMipCount = 15;

    /// @brief 一番近い深度から引く余白（D24 の 1 段の 2 つ分。深度の量子化で、見える物を消さない側に倒す）。
    inline constexpr float kHiZDepthBias = 2.0f / 16777215.0f;

    /// @brief 山の画面の外の値（遠い面。消しすぎない側）。
    inline constexpr float kHiZFarDepth = 1.0f;

    /// @brief 画面の 1 辺の画素の数から、山の段 0 の画素の数（半分の切り上げを 2 の冪に広げた数。0 なら 0）。
    [[nodiscard]] constexpr std::uint32_t ComputeHiZBaseSize(std::uint32_t screenSize) {
        if (screenSize == 0) {
            return 0;
        }
        const std::uint32_t half = (screenSize + 1) / 2;
        std::uint32_t size = 1;
        while (size < half) {
            size *= 2;
        }
        return size;
    }

    /// @brief 段 0 の 1 辺の画素の数から、段 mip の画素の数（半分ずつ。1 より小さくしない。D3D12 のミップの大きさと同じ）。
    [[nodiscard]] constexpr std::uint32_t ComputeHiZMipSize(std::uint32_t baseSize, std::uint32_t mip) {
        const std::uint32_t size = mip < 32 ? baseSize >> mip : 0;
        return size > 0 ? size : 1;
    }

    /// @brief 段 0 の大きさから、1 × 1 までの段の数（どちらかが 0 なら 0。kHiZMaxMipCount を超えるときも 0）。
    [[nodiscard]] std::uint32_t ComputeHiZMipCount(std::uint32_t baseWidth, std::uint32_t baseHeight);

    /// @brief 山で試すための値（視点 1 つ。TryMakeHiZTestParams で作る）。
    struct HiZTestParams final {
        Matrix m_view;                    ///< ワールド → ビュー（左手系。前が +z）
        float m_projectionScaleX = 0.0f;  ///< 射影の (0, 0)
        float m_projectionScaleY = 0.0f;  ///< 射影の (1, 1)
        float m_depthScale = 0.0f;        ///< 射影の (2, 2)（深度 = m_depthScale + m_depthOffset ÷ ビューの z）
        float m_depthOffset = 0.0f;       ///< 射影の (3, 2)
        float m_nearZ = 0.0f;             ///< 近い面のビューの z（深度が 0 の所）
        std::uint32_t m_screenWidth = 0;  ///< 山を作った画面の幅（画素）
        std::uint32_t m_screenHeight = 0; ///< 山を作った画面の高さ（画素）
        std::uint32_t m_mipCount = 0;     ///< 山の段の数
    };

    /// @brief ビューと射影の行列と画面の大きさから、試しの値を作る。
    /// @return 射影が左手系の対称な透視投影（DirectX の PerspectiveFovLH の形）でないとき（平行投影、ずらした投影など）、値が有限でないとき、画面か段の数が 0 か
    ///         画面の大きさと段の数が合わないときは std::nullopt（その視点は遮蔽で試さない）
    [[nodiscard]] std::optional<HiZTestParams> TryMakeHiZTestParams(const Matrix& view, const Matrix& projection, std::uint32_t screenWidth, std::uint32_t screenHeight,
        std::uint32_t mipCount);

    /// @brief 球が山の上で触れる所（ComputeHiZSphereFootprint の結果）。
    struct HiZSphereFootprint final {
        bool m_isTestable = false;   ///< 試せるか（false なら見えている扱い）
        float m_nearestDepth = 0.0f; ///< 球の一番近い深度（余白を引く前）
        std::uint32_t m_mip = 0;     ///< 読む段
        std::uint32_t m_x0 = 0;      ///< 読む 2 × 2 の左（段 m_mip の画素）
        std::uint32_t m_y0 = 0;      ///< 上
        std::uint32_t m_x1 = 0;      ///< 右（m_x0 か m_x0 + 1）
        std::uint32_t m_y1 = 0;      ///< 下（m_y0 か m_y0 + 1）
    };

    /// @brief 球（ワールドの中心と半径）が山の上で触れる段と 2 × 2 の画素と、一番近い深度を求める（決まり 1〜3）。
    [[nodiscard]] HiZSphereFootprint ComputeHiZSphereFootprint(const HiZTestParams& params, const Vector3& center, float radius);

    /// @brief CPU の山（Tests12 と式の確かめ用。段ごとの値を行の順に持つ）。
    struct HiZCpuPyramid final {
        std::uint32_t m_baseWidth = 0;          ///< 段 0 の幅
        std::uint32_t m_baseHeight = 0;         ///< 段 0 の高さ
        std::vector<std::vector<float>> m_mips; ///< 段ごとの値（大きさは ComputeHiZMipSize）

        /// @brief 段 mip の画素 (x, y) の値（範囲の外は遠い値）。
        [[nodiscard]] float Load(std::uint32_t mip, std::uint32_t x, std::uint32_t y) const;
    };

    /// @brief 画面の深度から CPU の山を作る（決まり 1〜3。depth は画素ごとに sampleCount 個の深度を並べ、画素は行の順）。
    /// @return 大きさが合わないか、段の数を作れないときは std::nullopt
    [[nodiscard]] std::optional<HiZCpuPyramid> TryBuildHiZCpuPyramid(std::span<const float> depth, std::uint32_t width, std::uint32_t height, std::uint32_t sampleCount);

    /// @brief 球が山で隠れているか（決まり 1〜4。山は params と同じ画面の大きさで作った物）。
    [[nodiscard]] bool IsSphereOccludedByHiZ(const HiZTestParams& params, const HiZCpuPyramid& pyramid, const Vector3& center, float radius);
} // namespace Engine
