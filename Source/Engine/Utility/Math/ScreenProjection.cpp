#include "Engine/Utility/Math/ScreenProjection.h"

#include <array>
#include <cmath>
#include <cstddef>

#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        [[nodiscard]] bool IsUsableScreenSize(const Vector2& screenSize) {
            return std::isfinite(screenSize.x) && std::isfinite(screenSize.y) && screenSize.x > 0.0f && screenSize.y > 0.0f;
        }
    } // namespace

    std::optional<ScreenPoint> TryProjectToScreen(const Vector3& worldPoint, const Vector2& screenSize, const Matrix& view, const Matrix& projection) {
        if (!IsUsableScreenSize(screenSize) || !IsFinite(worldPoint)) {
            return std::nullopt;
        }
        // ビューは平行移動と回転だけ（4 列目が 0, 0, 0, 1）なので、TransformPoint の w の割り算は 1 で割るだけ
        const Vector3 viewPoint = view.TransformPoint(worldPoint);
        // クリップの座標は、行ベクトル（v * M）の式で、w まで自分で求める（TransformPoint は w で割ってしまい、w の符号が分からない）
        std::array<float, 4> clip{};
        for (std::size_t column = 0; column < clip.size(); ++column) {
            const int c = static_cast<int>(column);
            clip[column] = viewPoint.x * projection.Get(0, c) + viewPoint.y * projection.Get(1, c) + viewPoint.z * projection.Get(2, c) + projection.Get(3, c);
        }
        const float w = clip[3];
        if (!std::isfinite(w) || !(w > Math::kEpsilon)) {
            return std::nullopt; // カメラの面か、その後ろ
        }
        // NDC を画面の点にする（D3D のビューポートの変換。D3D11 と D3D12 で同じ。Ray::TryFromScreenPoint の逆）
        const float ndcX = clip[0] / w;
        const float ndcY = clip[1] / w;
        const Vector2 position((ndcX + 1.0f) * 0.5f * screenSize.x, (1.0f - ndcY) * 0.5f * screenSize.y);
        if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
            return std::nullopt;
        }
        return ScreenPoint{ position, w };
    }

    std::optional<float> TryGetWorldLengthPerPixel(float depth, const Matrix& projection, float screenHeight) {
        const float scaleY = projection.Get(1, 1);
        if (!std::isfinite(depth) || !std::isfinite(screenHeight) || !std::isfinite(scaleY) || !(depth > 0.0f) || !(screenHeight > 0.0f) || !(scaleY > 0.0f)) {
            return std::nullopt;
        }
        const float denominator = scaleY * screenHeight;
        if (!std::isfinite(denominator) || !(denominator > 0.0f)) {
            return std::nullopt;
        }
        const float length = 2.0f * depth / denominator;
        if (!std::isfinite(length)) {
            return std::nullopt;
        }
        return length;
    }
} // namespace Engine
