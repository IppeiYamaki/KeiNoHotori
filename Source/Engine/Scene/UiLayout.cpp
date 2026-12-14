#include "Engine/Scene/UiLayout.h"

#include <cmath>

#include "Engine/Utility/Math/FiniteChecks.h"



namespace Engine {
    namespace {
        /// @brief 2 つの成分がどちらも有限で 0〜1 か。
        [[nodiscard]] bool IsFiniteInUnitRange(const Vector2& value) { return IsFinite(value) && value.x >= 0.0f && value.x <= 1.0f && value.y >= 0.0f && value.y <= 1.0f; }

        /// @brief a → b の辺に対して、点 p がどちら側か（外積の z。y が下向きの画面では、正なら時計回りの側）。
        [[nodiscard]] float EdgeSide(const Vector2& a, const Vector2& b, const Vector2& p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); }

        /// @brief 4 つの角（左上・右上・左下・右下）の四角に、有限で 0 でない面積があるか（上の辺と左の辺の外積。回した平行四辺形の面積）。
        [[nodiscard]] bool HasArea(const std::array<Vector2, 4>& corners) {
            const float area = EdgeSide(corners[0], corners[1], corners[2]);
            return std::isfinite(area) && std::abs(area) > 0.0f;
        }
    } // namespace

    bool IsValidUiCanvasSettings(const UiCanvasSettings& settings) {
        return IsFinite(settings.m_referenceResolution) && settings.m_referenceResolution.x > 0.0f && settings.m_referenceResolution.y > 0.0f &&
            std::isfinite(settings.m_matchWidthOrHeight) && settings.m_matchWidthOrHeight >= 0.0f && settings.m_matchWidthOrHeight <= 1.0f;
    }

    bool IsValidUiRectLayout(const UiRectLayout& layout) {
        return IsFiniteInUnitRange(layout.m_anchorMin) && IsFiniteInUnitRange(layout.m_anchorMax) && layout.m_anchorMin.x <= layout.m_anchorMax.x &&
            layout.m_anchorMin.y <= layout.m_anchorMax.y && IsFinite(layout.m_pivot) && IsFinite(layout.m_anchoredPosition) && IsFinite(layout.m_sizeDelta) &&
            std::isfinite(layout.m_rotation);
    }

    float ComputeUiCanvasScale(int screenWidth, int screenHeight, const UiCanvasSettings& settings) {
        if (screenWidth <= 0 || screenHeight <= 0 || !IsValidUiCanvasSettings(settings)) {
            return 0.0f;
        }
        const float widthRatio = static_cast<float>(screenWidth) / settings.m_referenceResolution.x;
        const float heightRatio = static_cast<float>(screenHeight) / settings.m_referenceResolution.y;
        // 比の対数を、合わせの値で線形に混ぜるのと同じ（合わせ 0 なら幅の比、1 なら高さの比そのもの）
        const float match = settings.m_matchWidthOrHeight;
        return std::pow(widthRatio, 1.0f - match) * std::pow(heightRatio, match);
    }

    bool TryBuildUiQuad(int screenWidth, int screenHeight, const UiCanvasSettings& settings, const UiRectLayout& layout, std::array<Vector2, 4>& outCorners) {
        const float scale = ComputeUiCanvasScale(screenWidth, screenHeight, settings);
        // 画面が 0 の大きさか設定が使えない（倍率 0）、倍率が有限でない、置き方が使えない値なら作らない
        if (!(scale > 0.0f) || !std::isfinite(scale) || !IsValidUiRectLayout(layout)) {
            return false;
        }
        const float screenHeightPixels = static_cast<float>(screenHeight);
        // 画面の大きさを、置き方の単位（基準の解像度の画素）で表す
        const Vector2 canvasSize(static_cast<float>(screenWidth) / scale, screenHeightPixels / scale);
        const Vector2 anchorMin(layout.m_anchorMin.x * canvasSize.x, layout.m_anchorMin.y * canvasSize.y);
        const Vector2 anchorMax(layout.m_anchorMax.x * canvasSize.x, layout.m_anchorMax.y * canvasSize.y);
        const Vector2 size(anchorMax.x - anchorMin.x + layout.m_sizeDelta.x, anchorMax.y - anchorMin.y + layout.m_sizeDelta.y);
        // 大きさが 0 以下の軸があれば描かない（NaN も、比べが false になるので断る）
        if (!(size.x > 0.0f) || !(size.y > 0.0f)) {
            return false;
        }
        // ピボットの位置は、アンカーの最小と最大をピボットで混ぜた点から、アンカーからの位置だけずらした所
        const Vector2 pivotPosition(anchorMin.x + (anchorMax.x - anchorMin.x) * layout.m_pivot.x + layout.m_anchoredPosition.x,
            anchorMin.y + (anchorMax.y - anchorMin.y) * layout.m_pivot.y + layout.m_anchoredPosition.y);
        // ピボットから見た四角の縁（y は上向き）
        const float left = -layout.m_pivot.x * size.x;
        const float right = (1.0f - layout.m_pivot.x) * size.x;
        const float bottom = -layout.m_pivot.y * size.y;
        const float top = (1.0f - layout.m_pivot.y) * size.y;
        const float cosine = std::cos(layout.m_rotation);
        const float sine = std::sin(layout.m_rotation);
        // ピボットの周りに左回り（y は上向き）に回してから、画面の画素（y は下向き）にする
        const auto toPixel = [&](float x, float y) {
            const float unitX = pivotPosition.x + x * cosine - y * sine;
            const float unitY = pivotPosition.y + x * sine + y * cosine;
            return Vector2(unitX * scale, screenHeightPixels - unitY * scale);
        };
        const std::array<Vector2, 4> corners = { toPixel(left, top), toPixel(right, top), toPixel(left, bottom), toPixel(right, bottom) };
        for (const Vector2& corner : corners) {
            if (!IsFinite(corner)) {
                return false;
            }
        }
        // 画素にした後で、float の丸めで潰れた四角（面積 0。とても遠い位置や、とても小さい大きさ）は作らない（描いても何も出ず、当たりだけが
        // 線の上や画面のどこでも true になるので）
        if (!HasArea(corners)) {
            return false;
        }
        outCorners = corners;
        return true;
    }

    bool TryBuildUiRectFrame(int screenWidth, int screenHeight, const UiCanvasSettings& settings, const UiRectLayout& layout, UiRectFrame& outFrame) {
        // 角は TryBuildUiQuad のまま作る（UiImage と同じ値にするため）。大きさは、同じ式で単位のまま求める
        std::array<Vector2, 4> corners;
        if (!TryBuildUiQuad(screenWidth, screenHeight, settings, layout, corners)) {
            return false;
        }
        // TryBuildUiQuad が作れたなら倍率は 0 より大きいが、割る前にもう一度断る（0 で割る道を残さない）
        const float scale = ComputeUiCanvasScale(screenWidth, screenHeight, settings);
        if (!(scale > 0.0f)) {
            return false;
        }
        const Vector2 canvasSize(static_cast<float>(screenWidth) / scale, static_cast<float>(screenHeight) / scale);
        outFrame.m_corners = corners;
        outFrame.m_size = Vector2((layout.m_anchorMax.x - layout.m_anchorMin.x) * canvasSize.x + layout.m_sizeDelta.x,
            (layout.m_anchorMax.y - layout.m_anchorMin.y) * canvasSize.y + layout.m_sizeDelta.y);
        return true;
    }

    bool TryBuildUiRectFrameInParent(const UiRectFrame& parent, const UiRectLayout& layout, UiRectFrame& outFrame) {
        if (!IsValidUiRectLayout(layout) || !(parent.m_size.x > 0.0f) || !(parent.m_size.y > 0.0f) || !std::isfinite(parent.m_size.x) || !std::isfinite(parent.m_size.y) ||
            !HasArea(parent.m_corners)) {
            return false;
        }
        // 親の四角の中（左下が原点、y は上向き、基準の解像度の画素）で、画面が親のとき（TryBuildUiQuad）と同じ式で置く
        const Vector2 anchorMin(layout.m_anchorMin.x * parent.m_size.x, layout.m_anchorMin.y * parent.m_size.y);
        const Vector2 anchorMax(layout.m_anchorMax.x * parent.m_size.x, layout.m_anchorMax.y * parent.m_size.y);
        const Vector2 size(anchorMax.x - anchorMin.x + layout.m_sizeDelta.x, anchorMax.y - anchorMin.y + layout.m_sizeDelta.y);
        if (!(size.x > 0.0f) || !(size.y > 0.0f)) {
            return false;
        }
        const Vector2 pivotPosition(anchorMin.x + (anchorMax.x - anchorMin.x) * layout.m_pivot.x + layout.m_anchoredPosition.x,
            anchorMin.y + (anchorMax.y - anchorMin.y) * layout.m_pivot.y + layout.m_anchoredPosition.y);
        const float left = -layout.m_pivot.x * size.x;
        const float right = (1.0f - layout.m_pivot.x) * size.x;
        const float bottom = -layout.m_pivot.y * size.y;
        const float top = (1.0f - layout.m_pivot.y) * size.y;
        const float cosine = std::cos(layout.m_rotation);
        const float sine = std::sin(layout.m_rotation);
        // 親の四角の中の点を、親の左下の角から、親の右向きと上向き（画面の画素で、1 単位あたり）に進めて画面の画素にする（親の回転と倍率と y の向きを含む）
        const Vector2& parentBottomLeft = parent.m_corners[2];
        const Vector2 rightPerUnit((parent.m_corners[3].x - parent.m_corners[2].x) / parent.m_size.x, (parent.m_corners[3].y - parent.m_corners[2].y) / parent.m_size.x);
        const Vector2 upPerUnit((parent.m_corners[0].x - parent.m_corners[2].x) / parent.m_size.y, (parent.m_corners[0].y - parent.m_corners[2].y) / parent.m_size.y);
        const auto toPixel = [&](float x, float y) {
            const float unitX = pivotPosition.x + x * cosine - y * sine;
            const float unitY = pivotPosition.y + x * sine + y * cosine;
            return Vector2(parentBottomLeft.x + rightPerUnit.x * unitX + upPerUnit.x * unitY, parentBottomLeft.y + rightPerUnit.y * unitX + upPerUnit.y * unitY);
        };
        const std::array<Vector2, 4> corners = { toPixel(left, top), toPixel(right, top), toPixel(left, bottom), toPixel(right, bottom) };
        for (const Vector2& corner : corners) {
            if (!IsFinite(corner)) {
                return false;
            }
        }
        if (!HasArea(corners)) {
            return false;
        }
        outFrame.m_corners = corners;
        outFrame.m_size = size;
        return true;
    }

    Vector2 MapUiRectPoint(const UiRectFrame& frame, const Vector2& point) {
        const Vector2& topLeft = frame.m_corners[0];
        const Vector2 right = frame.m_corners[1] - topLeft;
        const Vector2 down = frame.m_corners[2] - topLeft;
        // TryBuildUiRectFrame で作った四角の大きさは 0 より大きい。作っていない四角（大きさ 0）では割らずに、左上の角を返す
        const float u = frame.m_size.x > 0.0f ? point.x / frame.m_size.x : 0.0f;
        const float v = frame.m_size.y > 0.0f ? point.y / frame.m_size.y : 0.0f;
        return Vector2(topLeft.x + right.x * u + down.x * v, topLeft.y + right.y * u + down.y * v);
    }

    bool IsPointInsideUiQuad(const std::array<Vector2, 4>& corners, const Vector2& point) {
        // 面積の無い四角（角が同じ点や同じ線の上）は、辺の向きが 0 になり、どの点も同じ側に見えてしまうので、どの点も中にしない
        if (!HasArea(corners)) {
            return false;
        }
        // 角は 左上・右上・左下・右下 の順なので、周りの順（左上 → 右上 → 右下 → 左下）の 4 つの辺で、点がどれも同じ側（縁の上を含む）なら中
        const std::array<float, 4> sides = {
            EdgeSide(corners[0], corners[1], point),
            EdgeSide(corners[1], corners[3], point),
            EdgeSide(corners[3], corners[2], point),
            EdgeSide(corners[2], corners[0], point),
        };
        const bool isAllNotNegative = sides[0] >= 0.0f && sides[1] >= 0.0f && sides[2] >= 0.0f && sides[3] >= 0.0f;
        const bool isAllNotPositive = sides[0] <= 0.0f && sides[1] <= 0.0f && sides[2] <= 0.0f && sides[3] <= 0.0f;
        return isAllNotNegative || isAllNotPositive;
    }


} // namespace Engine
