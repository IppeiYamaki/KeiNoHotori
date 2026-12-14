#include "Engine/Graphics/Terrain/RiverPath.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <utility>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Vector2.h"

namespace Engine {
    namespace {
        /// @brief 水位が上がったと見る差（メートル。丸めの差を数えない）。
        constexpr float kRisingLevelTolerance = 1.0e-4f;
        /// @brief SubdivideRiverPathPoints の、制御点の間を分ける数の最大。
        constexpr std::uint32_t kMaxSubdivisionsPerSpan = 4096;
        /// @brief 曲線の節の間隔の最小（同じ位置の制御点で 0 で割らないように）。
        constexpr float kMinKnotInterval = 1.0e-3f;

        /// @brief 2 点の水平の距離（x と z だけ）。
        [[nodiscard]] float GetHorizontalDistance(const Vector3& from, const Vector3& to) {
            const float dx = to.x - from.x;
            const float dz = to.z - from.z;
            return std::sqrt(dx * dx + dz * dz);
        }

        /// @brief 0〜RiverPath::kMaxExtent の有限の値か（allowsZero でなければ、0 は受けない）。
        [[nodiscard]] bool IsValidExtent(float value, bool allowsZero) {
            return std::isfinite(value) && (allowsZero ? value >= 0.0f : value > 0.0f) && value <= RiverPath::kMaxExtent;
        }

        /// @brief 求心の Catmull-Rom の節の間隔（2 点の距離の平方根。kMinKnotInterval 以上）。
        [[nodiscard]] float GetKnotInterval(const Vector2& from, const Vector2& to) { return std::max(std::sqrt((to - from).Length()), kMinKnotInterval); }

        /// @brief p1 と p2 の間の、求心の Catmull-Rom の曲線の点（s は 0〜1。p0 と p3 は前後の点。Barry と Goldman の形）。
        [[nodiscard]] Vector2 EvaluateCatmullRom(const Vector2& p0, const Vector2& p1, const Vector2& p2, const Vector2& p3, float s) {
            const float t0 = 0.0f;
            const float t1 = t0 + GetKnotInterval(p0, p1);
            const float t2 = t1 + GetKnotInterval(p1, p2);
            const float t3 = t2 + GetKnotInterval(p2, p3);
            const float t = Math::Lerp(t1, t2, s);
            const Vector2 a1 = p0 * ((t1 - t) / (t1 - t0)) + p1 * ((t - t0) / (t1 - t0));
            const Vector2 a2 = p1 * ((t2 - t) / (t2 - t1)) + p2 * ((t - t1) / (t2 - t1));
            const Vector2 a3 = p2 * ((t3 - t) / (t3 - t2)) + p3 * ((t - t2) / (t3 - t2));
            const Vector2 b1 = a1 * ((t2 - t) / (t2 - t0)) + a2 * ((t - t0) / (t2 - t0));
            const Vector2 b2 = a2 * ((t3 - t) / (t3 - t1)) + a3 * ((t - t1) / (t3 - t1));
            return b1 * ((t2 - t) / (t2 - t1)) + b2 * ((t - t1) / (t2 - t1));
        }

        /// @brief 点の水平の位置（x と z）。
        [[nodiscard]] Vector2 ToHorizontal(const Vector3& position) { return Vector2(position.x, position.z); }
    } // namespace

    std::optional<RiverPath> RiverPath::TryCreate(std::vector<RiverPathPoint> points) {
        if (points.size() < kMinPointCount || points.size() > kMaxPointCount) {
            ENGINE_LOG_ERROR(std::format("failed: river path point count {} is out of range ({} to {}).", points.size(), kMinPointCount, kMaxPointCount));
            return std::nullopt;
        }
        for (std::size_t index = 0; index < points.size(); ++index) {
            const RiverPathPoint& point = points[index];
            if (!std::isfinite(point.m_position.x) || !std::isfinite(point.m_position.y) || !std::isfinite(point.m_position.z)) {
                ENGINE_LOG_ERROR(std::format("failed: river path point {} has a position that is not finite.", index));
                return std::nullopt;
            }
            if (!IsValidExtent(point.m_width, false) || !IsValidExtent(point.m_depth, true) || !IsValidExtent(point.m_bankWidth, true)) {
                ENGINE_LOG_ERROR(std::format(
                    "failed: river path point {} has a width {}, depth {} or bank width {} out of range (width above 0, depth and bank width 0 or more, all up to {}).",
                    index, point.m_width, point.m_depth, point.m_bankWidth, kMaxExtent));
                return std::nullopt;
            }
        }
        if (points.back().m_isWaterfall) {
            ENGINE_LOG_ERROR("failed: the last river path point cannot be a waterfall (there is no next point).");
            return std::nullopt;
        }
        RiverPath path;
        path.m_distancesAlong.reserve(points.size());
        path.m_distancesAlong.push_back(0.0f);
        std::size_t risingCount = 0;
        std::size_t firstRising = 0;
        for (std::size_t index = 1; index < points.size(); ++index) {
            const float length = GetHorizontalDistance(points[index - 1].m_position, points[index].m_position);
            // 遠すぎて距離が inf になった 2 点も、ここで外れる
            if (!(length >= kMinSegmentLength) || !std::isfinite(path.m_distancesAlong.back() + length)) {
                ENGINE_LOG_ERROR(std::format("failed: river path points {} and {} are closer than {} m horizontally, or too far apart (distance {}).", index - 1, index,
                    kMinSegmentLength, length));
                return std::nullopt;
            }
            path.m_distancesAlong.push_back(path.m_distancesAlong.back() + length);
            if (points[index].m_position.y > points[index - 1].m_position.y + kRisingLevelTolerance) {
                if (risingCount == 0) {
                    firstRising = index - 1;
                }
                ++risingCount;
            }
        }
        if (risingCount > 0) {
            ENGINE_LOG_WARN(std::format("river path: the water level rises downstream in {} segment(s) (first: segment {}). Water will not flow down there.", risingCount,
                firstRising));
        }
        path.m_points = std::move(points);
        return path;
    }

    RiverPathPoint RiverPath::Evaluate(std::size_t segment, float t) const {
        ENGINE_ASSERT(segment < GetSegmentCount(), "River path segment index is out of range.");
        const std::size_t index = std::min(segment, GetSegmentCount() - 1);
        const RiverPathPoint& from = m_points[index];
        const RiverPathPoint& to = m_points[index + 1];
        const float clamped = std::isnan(t) ? 0.0f : std::clamp(t, 0.0f, 1.0f);
        RiverPathPoint result;
        result.m_position.x = Math::Lerp(from.m_position.x, to.m_position.x, clamped);
        result.m_position.z = Math::Lerp(from.m_position.z, to.m_position.z, clamped);
        result.m_isWaterfall = from.m_isWaterfall;
        if (from.m_isWaterfall) {
            // 滝の区間は、落ちた後（下流の点）の値で一定
            result.m_position.y = to.m_position.y;
            result.m_width = to.m_width;
            result.m_depth = to.m_depth;
            result.m_bankWidth = to.m_bankWidth;
            return result;
        }
        result.m_position.y = Math::Lerp(from.m_position.y, to.m_position.y, clamped);
        result.m_width = Math::Lerp(from.m_width, to.m_width, clamped);
        result.m_depth = Math::Lerp(from.m_depth, to.m_depth, clamped);
        result.m_bankWidth = Math::Lerp(from.m_bankWidth, to.m_bankWidth, clamped);
        return result;
    }

    std::optional<RiverPathNearest> RiverPath::TryFindNearest(float x, float z) const {
        if (!std::isfinite(x) || !std::isfinite(z)) {
            return std::nullopt;
        }
        float bestDistanceSquared = std::numeric_limits<float>::infinity();
        std::size_t bestSegment = 0;
        float bestT = 0.0f;
        for (std::size_t segment = 0; segment < GetSegmentCount(); ++segment) {
            const Vector3& from = m_points[segment].m_position;
            const Vector3& to = m_points[segment + 1].m_position;
            const float alongX = to.x - from.x;
            const float alongZ = to.z - from.z;
            // 区間の長さは kMinSegmentLength 以上（TryCreate が確かめた）
            const float t = std::clamp(((x - from.x) * alongX + (z - from.z) * alongZ) / (alongX * alongX + alongZ * alongZ), 0.0f, 1.0f);
            const float offsetX = x - (from.x + alongX * t);
            const float offsetZ = z - (from.z + alongZ * t);
            const float distanceSquared = offsetX * offsetX + offsetZ * offsetZ;
            if (distanceSquared < bestDistanceSquared) { // 同じ距離なら、先に見た上流の側の区間のまま
                bestDistanceSquared = distanceSquared;
                bestSegment = segment;
                bestT = t;
            }
        }
        const Vector3& from = m_points[bestSegment].m_position;
        const Vector3& to = m_points[bestSegment + 1].m_position;
        const float segmentLength = GetHorizontalDistance(from, to); // 積み上げた距離の差でなく、2 点から測る（長い線でも向きの長さが 1 になる）
        RiverPathNearest nearest;
        nearest.m_point = Evaluate(bestSegment, bestT);
        nearest.m_flowDirection = Vector3((to.x - from.x) / segmentLength, 0.0f, (to.z - from.z) / segmentLength);
        nearest.m_distance = std::sqrt(bestDistanceSquared);
        nearest.m_distanceAlong = m_distancesAlong[bestSegment] + segmentLength * bestT;
        nearest.m_segment = bestSegment;
        return nearest;
    }

    std::vector<RiverPathPoint> SubdivideRiverPathPoints(std::span<const RiverPathPoint> controlPoints, float spacing) {
        if (controlPoints.size() < 2) {
            ENGINE_LOG_ERROR(std::format("failed: river path subdivision needs 2 or more control points ({} given).", controlPoints.size()));
            return {};
        }
        if (!std::isfinite(spacing) || !(spacing > 0.0f)) {
            ENGINE_LOG_ERROR(std::format("failed: river path subdivision spacing {} must be above 0.", spacing));
            return {};
        }
        // 制御点の間ごとの分ける数（滝の区間は分けない。距離が NaN なら 1 のまま）
        const std::size_t spanCount = controlPoints.size() - 1;
        std::vector<std::uint32_t> counts(spanCount, 1);
        std::size_t total = 1;
        for (std::size_t span = 0; span < spanCount; ++span) {
            if (!controlPoints[span].m_isWaterfall) {
                const float wanted = std::ceil(GetHorizontalDistance(controlPoints[span].m_position, controlPoints[span + 1].m_position) / spacing);
                if (wanted >= 1.0f) {
                    counts[span] = wanted <= static_cast<float>(kMaxSubdivisionsPerSpan) ? static_cast<std::uint32_t>(wanted) : kMaxSubdivisionsPerSpan;
                }
            }
            total += counts[span];
        }
        if (total > RiverPath::kMaxPointCount) {
            ENGINE_LOG_ERROR(std::format("failed: river path subdivision would make {} points (the maximum is {}); use a larger spacing.", total, RiverPath::kMaxPointCount));
            return {};
        }
        std::vector<RiverPathPoint> points;
        points.reserve(total);
        for (std::size_t span = 0; span < spanCount; ++span) {
            const RiverPathPoint& from = controlPoints[span];
            const RiverPathPoint& to = controlPoints[span + 1];
            points.push_back(from);
            if (counts[span] <= 1) {
                continue;
            }
            // 前後の制御点（線の端では、端の区間を外へ折り返した点）
            const Vector2 p1 = ToHorizontal(from.m_position);
            const Vector2 p2 = ToHorizontal(to.m_position);
            const Vector2 p0 = span > 0 ? ToHorizontal(controlPoints[span - 1].m_position) : p1 - (p2 - p1);
            const Vector2 p3 = span + 2 < controlPoints.size() ? ToHorizontal(controlPoints[span + 2].m_position) : p2 + (p2 - p1);
            for (std::uint32_t step = 1; step < counts[span]; ++step) {
                const float s = static_cast<float>(step) / static_cast<float>(counts[span]);
                const Vector2 horizontal = EvaluateCatmullRom(p0, p1, p2, p3, s);
                RiverPathPoint point;
                point.m_position = Vector3(horizontal.x, Math::Lerp(from.m_position.y, to.m_position.y, s), horizontal.y);
                point.m_width = Math::Lerp(from.m_width, to.m_width, s);
                point.m_depth = Math::Lerp(from.m_depth, to.m_depth, s);
                point.m_bankWidth = Math::Lerp(from.m_bankWidth, to.m_bankWidth, s);
                points.push_back(point);
            }
        }
        points.push_back(controlPoints.back());
        return points;
    }
} // namespace Engine
