#include "Engine/Render/ShadowCascadeFitting.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Math/FiniteChecks.h"

namespace Engine {
    namespace {
        static_assert(ShadowCascades::kMaxCount == kMaxShadowCascades, "ShadowCascades::kMaxCount must match kMaxShadowCascades.");

        /// @brief 段の境目の、対数の分け方を混ぜる割合（0 は等分、1 は対数。よく使われる practical split）。
        constexpr float kSplitLogRatio = 0.5f;

        /// @brief 範囲の球の半径を切り上げる単位（m）。
        constexpr float kRadiusQuantum = 1.0f / 16.0f;

        /// @brief 範囲の球の外側に足す余白（影の絵のテクセルの数）。中心を格子に合わせて動かす分（斜めで √2）、受ける側の PCF の余白（1.5）、
        ///        法線のずらし（既定 1。光に対して傾いた面では 3 倍まで。Shadow.hlsli）の分。足さないと、段の端の角が枠の外か、受ける側が
        ///        光の当たる扱いにする余白に入る。
        constexpr float kEdgeMarginTexels = 6.0f;

        /// @brief 光の向きの Y の大きさがこの値以上なら、光の空間の上の向きを Y でなく Z にする（平行に近い軸から作らない）。
        constexpr float kUpParallelThreshold = 0.99f;

        /// @brief 近い面の角から遠い面の角への線の上の、ビューの深さ depth の点（ビューの空間。深さは線に沿って一様に変わる）。
        [[nodiscard]] Vector3 PointAtDepth(const Vector3& nearCorner, const Vector3& farCorner, float nearDepth, float farDepth, float depth) {
            return Lerp(nearCorner, farCorner, (depth - nearDepth) / (farDepth - nearDepth));
        }

        /// @brief 受ける側（Shadow.hlsli）が、段 cascade の終わりの近くで次の段と混ぜ始めるビューの深さ。段 0 の始まりは 0 として測る（受ける側と同じ）。
        [[nodiscard]] float GetBlendStart(const std::array<float, ShadowCascades::kMaxCount>& splits, std::uint32_t cascade) {
            const float end = splits[cascade];
            const float start = cascade > 0 ? splits[cascade - 1] : 0.0f;
            return end - (end - start) * kShadowCascadeBlendRatio;
        }
    } // namespace

    float ResolveVegetationShadowDistance(const LightData& light) {
        const float distance = light.m_vegetationShadowDistance;
        return std::isfinite(distance) && distance > 0.0f ? std::min(distance, light.m_shadowDistance) : light.m_shadowDistance;
    }

    ShadowCascades FitShadowCascades(const RenderView& view, const LightData& light, std::uint32_t tileSize) {
        ShadowCascades cascades;
        if (!light.m_shouldCastShadows || light.m_shadowCascadeCount == 0 || tileSize == 0 || !(light.m_shadowDistance > 0.0f) || !std::isfinite(light.m_shadowDistance)) {
            return cascades;
        }
        const float directionLength = light.m_direction.Length();
        if (!IsFinite(light.m_direction) || !(directionLength > 0.0f)) {
            return cascades;
        }
        const Vector3 direction = light.m_direction / directionLength;

        // 視錐台の角（近い面と遠い面の 4 つずつ）は、射影だけの逆行列で、ビューの空間に戻す（カメラの姿勢によらず毎フレーム同じ値になる。
        // ビューと射影を掛けた行列の逆行列で戻すと、遠い面が遠いほど float の桁が落ち、カメラを回すたびに半径が揺れて影の縁が跳ぶ）
        bool isProjectionInvertible = false;
        const Matrix inverseProjection = view.m_projection.Inverse(&isProjectionInvertible);
        bool isViewInvertible = false;
        const Matrix inverseView = view.m_view.Inverse(&isViewInvertible);
        if (!isProjectionInvertible || !isViewInvertible) {
            return cascades;
        }
        constexpr std::array<float, 2> kSigns = { -1.0f, 1.0f };
        std::array<Vector3, 4> nearCorners;
        std::array<Vector3, 4> farCorners;
        std::size_t cornerIndex = 0;
        for (const float y : kSigns) {
            for (const float x : kSigns) {
                nearCorners[cornerIndex] = inverseProjection.TransformPoint(Vector3(x, y, 0.0f));
                farCorners[cornerIndex] = inverseProjection.TransformPoint(Vector3(x, y, 1.0f));
                ++cornerIndex;
            }
        }
        const float nearDepth = nearCorners[0].z;
        const float farDepth = farCorners[0].z;
        if (!std::isfinite(nearDepth) || !std::isfinite(farDepth) || !(farDepth > nearDepth)) {
            return cascades;
        }
        const float shadowFar = std::min(light.m_shadowDistance, farDepth);
        if (!(shadowFar > nearDepth)) {
            return cascades;
        }

        // 段の終わり: 等分と対数を混ぜる（近い面が 0 以下なら等分だけ）。最後の段は、ちょうど影の距離（か遠い面）
        const std::uint32_t count = std::min(light.m_shadowCascadeCount, ShadowCascades::kMaxCount);
        std::array<float, ShadowCascades::kMaxCount> splits{};
        for (std::uint32_t i = 0; i < count; ++i) {
            const float t = static_cast<float>(i + 1) / static_cast<float>(count);
            const float uniformSplit = nearDepth + (shadowFar - nearDepth) * t;
            const float logSplit = nearDepth > 0.0f ? nearDepth * std::pow(shadowFar / nearDepth, t) : uniformSplit;
            splits[i] = i + 1 == count ? shadowFar : uniformSplit + (logSplit - uniformSplit) * kSplitLogRatio;
        }

        // 光の向きの空間（原点を通る回転だけ）。範囲の球の中心を、この空間の x と y でテクセルの格子に合わせる
        const Vector3 up = std::abs(direction.y) < kUpParallelThreshold ? Vector3::Up() : Vector3::Forward();
        const Matrix lightRotation = Matrix::LookTo(Vector3::Zero(), direction, up);
        const Matrix inverseLightRotation = lightRotation.Inverse();
        // 光の手前（範囲の球の外）の物も影を落とすように、見る位置を離す距離
        const float casterExtension = light.m_shadowDistance;
        for (std::uint32_t i = 0; i < count; ++i) {
            // 段 i は、前の段の終わりの近くで次の段と混ぜる帯（受ける側が段 i を読む所）から、自分の終わりまでを囲む
            const float sliceStart = i == 0 ? nearDepth : std::max(nearDepth, GetBlendStart(splits, i - 1));
            const float sliceEnd = splits[i];

            // この段の部分の視錐台の 8 つの角を囲む球（ビューの空間で求めるので、半径はカメラの姿勢によらない）
            std::array<Vector3, 8> sliceCorners;
            for (std::size_t k = 0; k < 4; ++k) {
                sliceCorners[k] = PointAtDepth(nearCorners[k], farCorners[k], nearDepth, farDepth, sliceStart);
                sliceCorners[k + 4] = PointAtDepth(nearCorners[k], farCorners[k], nearDepth, farDepth, sliceEnd);
            }
            Vector3 viewCenter = Vector3::Zero();
            for (const Vector3& corner : sliceCorners) {
                viewCenter += corner;
            }
            viewCenter /= static_cast<float>(sliceCorners.size());
            float radius = 0.0f;
            for (const Vector3& corner : sliceCorners) {
                radius = std::max(radius, (corner - viewCenter).Length());
            }
            // 余白のテクセルの分を足してから（テクセルの大きさは半径で決まるので、割合で足す）、1/16 m の単位に切り上げる
            radius /= 1.0f - 2.0f * kEdgeMarginTexels / static_cast<float>(tileSize);
            radius = std::max(std::ceil(radius / kRadiusQuantum) * kRadiusQuantum, kRadiusQuantum);
            const float texelSize = radius * 2.0f / static_cast<float>(tileSize);

            // 球の中心をワールドへ移し、光の向きの空間で 1 テクセルの格子に合わせる（正射影の中心が格子の上だけを動くので、影の縁の画素が揺れない）
            Vector3 lightSpaceCenter = lightRotation.TransformPoint(inverseView.TransformPoint(viewCenter));
            lightSpaceCenter.x = std::floor(lightSpaceCenter.x / texelSize) * texelSize;
            lightSpaceCenter.y = std::floor(lightSpaceCenter.y / texelSize) * texelSize;
            const Vector3 center = inverseLightRotation.TransformPoint(lightSpaceCenter);

            const float depthRange = radius * 2.0f + casterExtension;
            const Vector3 eye = center - direction * (radius + casterExtension);
            const Matrix lightView = Matrix::LookTo(eye, direction, up);
            const Matrix lightProjection = Matrix::Orthographic(radius * 2.0f, radius * 2.0f, 0.0f, depthRange);
            cascades.m_viewProjections[i] = lightView * lightProjection;
            cascades.m_splitDepths[i] = sliceEnd;
            cascades.m_texelSizes[i] = texelSize;
            cascades.m_depthBiases[i] = light.m_shadowDepthBias * texelSize / depthRange;
        }
        cascades.m_count = count;
        return cascades;
    }
} // namespace Engine
