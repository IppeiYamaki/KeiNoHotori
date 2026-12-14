#include "Engine/Render/WorldTextProjection.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief ビューの空間の点を、行ベクトル（v * M）の式でクリップの座標にする（w で割らない）。
        [[nodiscard]] std::array<float, 4> ToClip(const Vector3& viewPoint, const Matrix& projection) {
            std::array<float, 4> clip{};
            for (std::size_t column = 0; column < clip.size(); ++column) {
                const int c = static_cast<int>(column);
                clip[column] = viewPoint.x * projection.Get(0, c) + viewPoint.y * projection.Get(1, c) + viewPoint.z * projection.Get(2, c) + projection.Get(3, c);
            }
            return clip;
        }
    } // namespace

    float ComputeWorldTextFadeAlpha(float distance, float startDistance, float endDistance) {
        if (!(endDistance > 0.0f)) {
            return 1.0f; // 遠さで消さない
        }
        if (!(endDistance > startDistance)) {
            return distance < endDistance ? 1.0f : 0.0f; // 幅の無い段
        }
        return std::clamp((endDistance - distance) / (endDistance - startDistance), 0.0f, 1.0f);
    }

    std::optional<WorldTextProjection> TryProjectWorldText(const WorldTextItem& item, const Matrix& view, const Matrix& projection, const Vector3& cameraPosition,
        const Vector2& outputSize) {
        if (!IsFinite(outputSize) || !(outputSize.x > 0.0f) || !(outputSize.y > 0.0f) || !IsFinite(item.m_anchor)) {
            return std::nullopt;
        }
        const float fadeAlpha = ComputeWorldTextFadeAlpha((item.m_anchor - cameraPosition).Length(), item.m_fadeStartDistance, item.m_fadeEndDistance);
        if (!(fadeAlpha > 0.0f)) {
            return std::nullopt;
        }
        // ビューは平行移動と回転だけなので、TransformPoint の w の割り算は 1 で割るだけ
        const Vector3 viewPoint = view.TransformPoint(item.m_anchor);
        const std::array<float, 4> clip = ToClip(viewPoint, projection);
        const float w = clip[3];
        if (!std::isfinite(w) || !(w > Math::kEpsilon)) {
            return std::nullopt; // カメラの面か、その後ろ
        }
        WorldTextProjection result;
        result.m_screenAnchor = Vector2((clip[0] / w + 1.0f) * 0.5f * outputSize.x, (1.0f - clip[1] / w) * 0.5f * outputSize.y);
        result.m_viewDepth = w;
        result.m_fadeAlpha = fadeAlpha;
        if (item.m_sizeMode == WorldTextSizeMode::World) {
            // 画面に平行な 1 m は、NDC で projection(1,1) / w。画素にすると、その出力の高さの半分を掛ける
            result.m_pixelsPerUnit = projection.Get(1, 1) * 0.5f * outputSize.y / w;
        }
        else {
            result.m_pixelsPerUnit = item.m_screenScale;
        }
        if (!std::isfinite(result.m_pixelsPerUnit) || !(result.m_pixelsPerUnit > 0.0f) || !IsFinite(result.m_screenAnchor)) {
            return std::nullopt;
        }
        // 物の陰を比べる深度: 点をカメラの前の向き（ビューの空間の z）へ深度のずらしの分だけ寄せる（画面の位置は変えない）。寄せた点がカメラの面の手前に出たら 0（いつも手前）
        const float bias = std::isfinite(item.m_depthBias) ? std::max(item.m_depthBias, 0.0f) : 0.0f;
        const std::array<float, 4> biasedClip = ToClip(Vector3(viewPoint.x, viewPoint.y, viewPoint.z - bias), projection);
        const float biasedDepth = biasedClip[3] > Math::kEpsilon ? biasedClip[2] / biasedClip[3] : 0.0f;
        result.m_depth = std::isfinite(biasedDepth) ? std::clamp(biasedDepth, 0.0f, 1.0f) : 0.0f;
        return result;
    }
} // namespace Engine
