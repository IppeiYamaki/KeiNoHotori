#include "Engine/Render/PunctualLightCulling.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/Matrix.h"

namespace Engine {
    namespace {
        /// @brief cos(45 度)。スポットを包む球の作り方を、外側の半角がこの角度より大きいかで分ける。
        constexpr float kCosQuarterPi = 0.70710678f;

        /// @brief 包む球を、浮動小数の誤差の分だけ広げる量。半径に掛ける割合、足す長さ（m）、球の中心とカメラの位置の成分の大きさに掛ける割合
        ///        （ワールドの位置が原点から遠いほど、位置の引き算の誤差が大きい）。シェーダーが「光の範囲の中」と見た画素を、CPU が取りこぼさないため。
        constexpr float kBoundsRelativeMargin = 1.0f / 1024.0f;
        constexpr float kBoundsAbsoluteMargin = 1.0e-3f;
        constexpr float kBoundsCoordinateMargin = 4.0e-6f;

        /// @brief 視錐台の面で外すときの、GPU の切り方の誤差の分の余裕。GPU は、頂点のクリップ空間の位置を float で計算して、面の外かを決める（遠い面は
        ///        clip.z <= clip.w）ので、面の前後の位置で、決め方がぶれる。ぶれの幅（m）は、クリップ空間の値の誤差（座標の大きさ × float の最後の桁）÷
        ///        面の式の傾き（正規化する前の法線の長さ）。遠い面の式（w − z）は、傾きが 近い面 ÷ (遠い面 − 近い面)（近い面 0.1・遠い面 1,000 で約 1e-4）しか
        ///        無いので、ぶれが m の単位になる（見積もりで、近い面 0.1・遠い面 1,000 で 0.3〜1.4 m、カメラが原点から 3.6 km で 2〜4 m、近い面 0.01 で 6〜11 m。
        ///        遠い面のすぐ先の位置が、描かれることがある）。球の中心とカメラの位置の、原点からの距離の和に、この値と CullingPlane::m_errorScale（1 ÷ 傾き）を
        ///        掛けた長さだけ、面を外へずらして比べる。横・上下・近い面は、傾きが 1 前後なので、ほとんど足さない。値は、float の最後の桁（約 6e-8）の 8 倍
        ///        （見積もったぶれの 4 倍以上）。CPU の面の式そのものの誤差は、包む球を広げる量の中に収まる。
        constexpr float kCullingPlaneErrorMargin = 5.0e-7f;

        /// @brief 視錐台の面 1 つ（法線 · 点 + m_distance が 0 以上の側が内側。法線は長さ 1）。
        struct CullingPlane {
            Vector3 m_normal;
            float m_distance = 0.0f;
            float m_errorScale = 1.0f; ///< 1 ÷ 正規化する前の法線の長さ（面の式の傾き。クリップ空間の値の誤差が、何 m のぶれになるか。kCullingPlaneErrorMargin）
        };
        constexpr std::size_t kCullingPlaneCount = 6;
        constexpr std::size_t kFarCullingPlaneIndex = 5;

        /// @brief 成分の絶対値の最大。
        [[nodiscard]] float MaxAbsComponent(const Vector3& value) { return std::max({ std::abs(value.x), std::abs(value.y), std::abs(value.z) }); }

        /// @brief 光の向きを長さ 1 にする（長さが 0 か有限でなければ +Z）。光の記録と、スポットを包む球が、同じ向きを使う。
        [[nodiscard]] Vector3 NormalizeLightDirection(const Vector3& direction) {
            const float length = direction.Length();
            return std::isfinite(length) && length > 0.0f ? direction / length : Vector3(0.0f, 0.0f, 1.0f);
        }

        /// @brief ビュー × 投影の行列から、視錐台の 6 面（左・右・下・上・近い・遠い）を作る。行ベクトルに右から掛ける形なので、クリップの成分 j は
        ///        「点 × 列 j」。左手系で深度 0〜1 なので、近い面は z ≥ 0、遠い面は w − z ≥ 0（透視投影でも平行投影でも同じ式）。
        /// @return 要素が有限でないか、どれかの面の法線の長さが 0（行列がつぶれている）なら false（呼ぶ側は、視錐台で外さない）。遠い面だけは、法線の長さが
        ///         0 でも（遠い面 ÷ 近い面がとても大きい投影。行列の値が 1 に丸まって、w − z が 0 になる）、何も外さない面にして、ほかの 5 面で外す
        [[nodiscard]] bool TryMakeCullingPlanes(const Matrix& viewProjection, std::array<CullingPlane, kCullingPlaneCount>& outPlanes) {
            const auto column = [&viewProjection](int index) {
                return std::array<float, 4>{ viewProjection.Get(0, index), viewProjection.Get(1, index), viewProjection.Get(2, index), viewProjection.Get(3, index) };
            };
            const std::array<float, 4> x = column(0);
            const std::array<float, 4> y = column(1);
            const std::array<float, 4> z = column(2);
            const std::array<float, 4> w = column(3);
            std::array<std::array<float, 4>, kCullingPlaneCount> raw{};
            for (std::size_t i = 0; i < 4; ++i) {
                raw[0][i] = w[i] + x[i];
                raw[1][i] = w[i] - x[i];
                raw[2][i] = w[i] + y[i];
                raw[3][i] = w[i] - y[i];
                raw[4][i] = z[i];
                raw[5][i] = w[i] - z[i];
            }
            for (std::size_t planeIndex = 0; planeIndex < kCullingPlaneCount; ++planeIndex) {
                const Vector3 normal(raw[planeIndex][0], raw[planeIndex][1], raw[planeIndex][2]);
                const float length = normal.Length();
                if (planeIndex == kFarCullingPlaneIndex && length == 0.0f && std::isfinite(raw[planeIndex][3])) {
                    outPlanes[planeIndex] = CullingPlane{ Vector3(0.0f, 0.0f, 0.0f), std::numeric_limits<float>::infinity(), 0.0f }; // どの球も内側
                    continue;
                }
                if (!std::isfinite(length) || !(length > 0.0f) || !std::isfinite(raw[planeIndex][3])) {
                    return false;
                }
                outPlanes[planeIndex] = CullingPlane{ normal / length, raw[planeIndex][3] / length, 1.0f / length };
            }
            return true;
        }

        /// @brief 球が、どれかの面の外に丸ごと出ているか。中心か半径が有限でない球は、外に出ていない扱い（比べが成り立たないので、消さない）。
        /// @param coordinateMagnitude 球の中心とカメラの位置の、原点からの距離の和（面の式の誤差の分の余裕の元。kCullingPlaneErrorMargin）
        [[nodiscard]] bool IsOutsideCullingPlanes(const std::array<CullingPlane, kCullingPlaneCount>& planes, const PunctualLightBounds& bounds, float coordinateMagnitude) {
            for (const CullingPlane& plane : planes) {
                const float errorMargin = kCullingPlaneErrorMargin * coordinateMagnitude * plane.m_errorScale;
                if (plane.m_normal.Dot(bounds.m_center) + plane.m_distance < -(bounds.m_radius + errorMargin)) {
                    return true;
                }
            }
            return false;
        }
    } // namespace

    PunctualLightRecord MakePunctualLightRecord(const PunctualLightData& light, float fade) {
        const float invRangeSquared = 1.0f / (light.m_range * light.m_range);
        const Vector3 color = fade < 1.0f ? light.m_color * fade : light.m_color;
        const Vector3 direction = NormalizeLightDirection(light.m_direction);
        return PunctualLightRecord{ Vector4(light.m_position.x, light.m_position.y, light.m_position.z, invRangeSquared), Vector4(color.x, color.y, color.z, light.m_spotCosOuter),
            Vector4(direction.x, direction.y, direction.z, light.m_spotCosInner) };
    }

    bool IsPunctualLightUsable(const PunctualLightData& light) { return light.m_range > 0.0f && IsFinite(light.m_position); }

    PunctualLightBounds ComputePunctualLightBounds(const PunctualLightData& light) {
        // 点光源（cos が −2）と、外側の半角が 90 度以上のスポットは、届く球そのもの（NaN の cos も、広い方の球にする）
        if (!(light.m_spotCosOuter > 0.0f)) {
            return PunctualLightBounds{ light.m_position, light.m_range };
        }
        const Vector3 direction = NormalizeLightDirection(light.m_direction);
        const float cosHalfAngle = std::min(light.m_spotCosOuter, 1.0f);
        if (cosHalfAngle >= kCosQuarterPi) {
            // 半角が 45 度以下: 頂点と、円錐の縁の円（頂点から範囲だけ離れた、軸との角が半角の点）を通る球。円錐の中の点 p（頂点からの距離 s が範囲以下、
            // 軸との cos が cos(半角) 以上）は、中心までの距離の 2 乗が s² − 2 s c (軸との cos) + c² ≤ s² − s 範囲 + c² ≤ c²（c = 範囲 ÷ (2 cos(半角))）
            const float radius = light.m_range / (2.0f * cosHalfAngle);
            return PunctualLightBounds{ light.m_position + direction * radius, radius };
        }
        // 半角が 45 度より大きい: 縁の円を大円にする球。円錐の中の点から中心（軸の上の 範囲 × cos(半角) の所）までの距離の 2 乗は、s の 2 次式
        // s² − 2 s 範囲 cos²(半角) + 範囲² cos²(半角) 以下で、s = 0 と s = 範囲 の大きい方（範囲² sin²(半角)）を超えない
        return PunctualLightBounds{ light.m_position + direction * (light.m_range * cosHalfAngle), light.m_range * std::sqrt(1.0f - cosHalfAngle * cosHalfAngle) };
    }

    float ComputePunctualLightDistanceFade(float distance, float range, const PunctualLightCullingSettings& settings) {
        const float fadeStart = range * settings.m_fadeStartRangeScale;
        const float fadeEnd = range * settings.m_fadeEndRangeScale;
        // 近い光は、ちょうど 1（比べは「超えたら薄める」の形にして、範囲が +inf の光と、距離が NaN の光を薄めない）
        if (!(distance > fadeStart)) {
            return 1.0f;
        }
        if (!(distance < fadeEnd)) {
            return 0.0f;
        }
        return (fadeEnd - distance) / (fadeEnd - fadeStart);
    }

    void CullPunctualLights(std::span<const PunctualLightData> lights, const RenderView& view, const PunctualLightCullingSettings& settings, VisiblePunctualLights& outVisible) {
        ENGINE_ASSERT(settings.m_fadeStartRangeScale >= 0.0f && settings.m_fadeEndRangeScale > settings.m_fadeStartRangeScale, "The fade distances must be 0 <= start < end.");
        outVisible.m_records.clear();
        outVisible.m_bounds.clear();
        outVisible.m_sourceIndices.clear();
        outVisible.m_candidates.clear();
        outVisible.m_order.clear();
        outVisible.m_sceneCount = static_cast<std::uint32_t>(lights.size());
        outVisible.m_unusableCount = 0;
        outVisible.m_fadedOutCount = 0;
        outVisible.m_outsideCount = 0;
        outVisible.m_overLimitCount = 0;

        // 視錐台の面（行列がつぶれている視点（カメラの無い場面の単位行列ではなく、要素が NaN のときなど）は、視錐台では外さない）
        std::array<CullingPlane, kCullingPlaneCount> planes{};
        const bool hasPlanes = TryMakeCullingPlanes(view.m_view * view.m_projection, planes);
        const float eyeMagnitude = MaxAbsComponent(view.m_position);
        const float eyeDistance = view.m_position.Length();
        for (std::size_t i = 0; i < lights.size(); ++i) {
            const PunctualLightData& light = lights[i];
            // 値が使えない光（範囲が 0 以下か NaN、位置が有限でない）は外す（何も照らさないか、画素を NaN にするだけ）
            if (!IsPunctualLightUsable(light)) {
                ++outVisible.m_unusableCount;
                continue;
            }
            // 遠くの光を薄めて外す（光ごとに切れる。カメラの位置が有限でない視点は、距離が NaN になり、薄めない）
            const float distance = (light.m_position - view.m_position).Length();
            float fade = 1.0f;
            if (light.m_isDistanceFadeEnabled) {
                fade = ComputePunctualLightDistanceFade(distance, light.m_range, settings);
                if (!(fade > 0.0f)) {
                    ++outVisible.m_fadedOutCount;
                    continue;
                }
            }
            // 包む球（浮動小数の誤差の分だけ広げる）が、視錐台のどれかの面の外に丸ごと出ていれば外す
            PunctualLightBounds bounds = ComputePunctualLightBounds(light);
            bounds.m_radius = bounds.m_radius * (1.0f + kBoundsRelativeMargin) + kBoundsAbsoluteMargin + kBoundsCoordinateMargin * (MaxAbsComponent(bounds.m_center) + eyeMagnitude);
            if (hasPlanes && IsOutsideCullingPlanes(planes, bounds, bounds.m_center.Length() + eyeDistance)) {
                ++outVisible.m_outsideCount;
                continue;
            }
            // カメラから包む球の表面までの距離（球の中は 0）。範囲が無限の光（半径が有限でない）は、どこにでも届くので 0。ほかの有限でない値
            // （カメラの位置が有限でない視点）は、いちばん遠い物として並べる（NaN のまま並べると、並べ方の決まりが壊れる）
            const float centerDistance = (bounds.m_center - view.m_position).Length();
            float surfaceDistance = std::numeric_limits<float>::infinity();
            if (!std::isfinite(bounds.m_radius)) {
                surfaceDistance = 0.0f;
            }
            else if (std::isfinite(centerDistance)) {
                surfaceDistance = std::max(centerDistance - bounds.m_radius, 0.0f);
            }
            outVisible.m_candidates.push_back(PunctualLightCandidate{ static_cast<std::uint32_t>(i), fade, surfaceDistance, bounds, true });
        }

        // 上限を超えたら、カメラから包む球の表面までの近い順（同じなら登録の順）に、上限の数だけ残す（並びは、下で登録の順のまま書く）
        const std::size_t candidateCount = outVisible.m_candidates.size();
        if (candidateCount > settings.m_maxVisibleCount) {
            outVisible.m_order.resize(candidateCount);
            for (std::size_t i = 0; i < candidateCount; ++i) {
                outVisible.m_order[i] = static_cast<std::uint32_t>(i);
                outVisible.m_candidates[i].m_isKept = false;
            }
            const auto isNearer = [&candidates = outVisible.m_candidates](std::uint32_t lhs, std::uint32_t rhs) {
                const float lhsDistance = candidates[lhs].m_surfaceDistance;
                const float rhsDistance = candidates[rhs].m_surfaceDistance;
                return lhsDistance < rhsDistance || (lhsDistance == rhsDistance && lhs < rhs);
            };
            std::nth_element(outVisible.m_order.begin(), outVisible.m_order.begin() + static_cast<std::ptrdiff_t>(settings.m_maxVisibleCount), outVisible.m_order.end(), isNearer);
            for (std::size_t i = 0; i < settings.m_maxVisibleCount; ++i) {
                outVisible.m_candidates[outVisible.m_order[i]].m_isKept = true;
            }
            outVisible.m_overLimitCount = static_cast<std::uint32_t>(candidateCount - settings.m_maxVisibleCount);
        }

        const std::size_t keptCount = std::min<std::size_t>(candidateCount, settings.m_maxVisibleCount);
        outVisible.m_records.reserve(keptCount);
        outVisible.m_bounds.reserve(keptCount);
        outVisible.m_sourceIndices.reserve(keptCount);
        for (const PunctualLightCandidate& candidate : outVisible.m_candidates) {
            if (!candidate.m_isKept) {
                continue;
            }
            outVisible.m_records.push_back(MakePunctualLightRecord(lights[candidate.m_sourceIndex], candidate.m_fade));
            outVisible.m_bounds.push_back(candidate.m_bounds);
            outVisible.m_sourceIndices.push_back(candidate.m_sourceIndex);
        }
    }
} // namespace Engine
