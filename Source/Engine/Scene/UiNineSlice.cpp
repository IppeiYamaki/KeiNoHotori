#include "Engine/Scene/UiNineSlice.h"

#include <cmath>

namespace Engine {
    namespace {
        [[nodiscard]] bool IsFiniteAndNotNegative(float value) { return std::isfinite(value) && value >= 0.0f; }

        /// @brief 1 つの軸の両側の幅を、合わせて limit に収まるように同じ割合で縮める。
        void FitBorders(float limit, float& start, float& end) {
            const float total = start + end;
            if (total > limit && total > 0.0f) {
                const float ratio = limit / total;
                start *= ratio;
                end *= ratio;
            }
        }

        /// @brief 1 つの軸の、四角の中の 4 つの位置（基準の解像度の画素）と、UV の 4 つの位置を作る。
        /// @param size        四角の大きさ（その軸。0 より大きい）
        /// @param uvStart     UV の四角の手前の端（画面の左か上が読む UV）
        /// @param uvSize      UV の四角の大きさ（負なら裏返し）
        /// @param pixels      テクスチャの画素の大きさ（その軸）
        /// @param lowBorder   絵の手前の側（左か上）の枠の幅（テクスチャの画素）
        /// @param highBorder  絵の向こうの側（右か下）の枠の幅（テクスチャの画素）
        void BuildAxis(float size, float uvStart, float uvSize, float pixels, float lowBorder, float highBorder, float borderScale, std::array<float, 4>& outPositions,
            std::array<float, 4>& outUvs) {
            // 裏返しなら、画面の手前の側に、絵の向こうの側の枠が来る
            const bool isFlipped = uvSize < 0.0f;
            const float startBorder = isFlipped ? highBorder : lowBorder;
            const float endBorder = isFlipped ? lowBorder : highBorder;
            // 画面の側: 枠の幅 × 倍率。四角より大きければ縮める
            float startSize = startBorder * borderScale;
            float endSize = endBorder * borderScale;
            FitBorders(size, startSize, endSize);
            outPositions = { 0.0f, startSize, size - endSize, size };
            if (outPositions[2] < outPositions[1]) {
                outPositions[2] = outPositions[1]; // 丸めで真ん中が負の大きさにならないように
            }
            // UV の側: 枠の幅をテクスチャの割合にする。UV の四角より大きければ縮める
            float startUv = startBorder / pixels;
            float endUv = endBorder / pixels;
            FitBorders(std::abs(uvSize), startUv, endUv);
            const float direction = isFlipped ? -1.0f : 1.0f;
            outUvs = { uvStart, uvStart + direction * startUv, uvStart + uvSize - direction * endUv, uvStart + uvSize };
        }
    } // namespace

    bool IsValidUiNineSlice(const UiNineSlice& slice) {
        return IsFiniteAndNotNegative(slice.m_left) && IsFiniteAndNotNegative(slice.m_top) && IsFiniteAndNotNegative(slice.m_right) &&
               IsFiniteAndNotNegative(slice.m_bottom) && std::isfinite(slice.m_borderScale) && slice.m_borderScale > 0.0f;
    }

    bool IsUiNineSliceEnabled(const UiNineSlice& slice) {
        return IsValidUiNineSlice(slice) && (slice.m_left > 0.0f || slice.m_top > 0.0f || slice.m_right > 0.0f || slice.m_bottom > 0.0f);
    }

    std::size_t BuildUiNineSlicePieces(const UiRectFrame& frame, const Vector4& uvRect, const Vector2& textureSize, const UiNineSlice& slice,
        std::array<UiNineSlicePiece, 9>& outPieces) {
        if (!IsValidUiNineSlice(slice) || !(frame.m_size.x > 0.0f) || !(frame.m_size.y > 0.0f) || !std::isfinite(frame.m_size.x) || !std::isfinite(frame.m_size.y) ||
            !(textureSize.x > 0.0f) || !(textureSize.y > 0.0f) || !std::isfinite(textureSize.x) || !std::isfinite(textureSize.y) || !std::isfinite(uvRect.x) ||
            !std::isfinite(uvRect.y) || !std::isfinite(uvRect.z) || !std::isfinite(uvRect.w)) {
            return 0;
        }
        // 四角の中の位置は、四角の左上が原点（x は右、y は下。基準の解像度の画素。MapUiRectPoint の形）。v も下向きなので、上の枠が手前の側
        std::array<float, 4> xs{};
        std::array<float, 4> us{};
        std::array<float, 4> ys{};
        std::array<float, 4> vs{};
        BuildAxis(frame.m_size.x, uvRect.x, uvRect.z, textureSize.x, slice.m_left, slice.m_right, slice.m_borderScale, xs, us);
        BuildAxis(frame.m_size.y, uvRect.y, uvRect.w, textureSize.y, slice.m_top, slice.m_bottom, slice.m_borderScale, ys, vs);
        std::size_t count = 0;
        for (std::size_t row = 0; row < 3; ++row) {
            for (std::size_t column = 0; column < 3; ++column) {
                if (row == 1 && column == 1 && !slice.m_shouldDrawCenter) {
                    continue;
                }
                // 大きさ 0 の物（幅 0 の枠、縮めて無くなった真ん中）は積まない
                if (!(xs[column + 1] > xs[column]) || !(ys[row + 1] > ys[row])) {
                    continue;
                }
                UiNineSlicePiece& piece = outPieces[count];
                piece.m_corners = { MapUiRectPoint(frame, Vector2(xs[column], ys[row])), MapUiRectPoint(frame, Vector2(xs[column + 1], ys[row])),
                    MapUiRectPoint(frame, Vector2(xs[column], ys[row + 1])), MapUiRectPoint(frame, Vector2(xs[column + 1], ys[row + 1])) };
                piece.m_uvRect = Vector4(us[column], vs[row], us[column + 1], vs[row + 1]);
                ++count;
            }
        }
        return count;
    }
} // namespace Engine
