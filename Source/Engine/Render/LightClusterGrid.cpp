#include "Engine/Render/LightClusterGrid.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 箱の範囲を、浮動小数の誤差の分だけ広げる量（横と縦は箱の幅、奥は枚の厚さを 1 とした単位）。シェーダーが GPU の計算で出す箱の番号と、
        ///        CPU が出す範囲の端が、箱の境の所で 1 つ食い違っても、取りこぼさないため（GPU の log2 と割り算は、CPU と最後の桁が違うことがある）。
        constexpr float kClusterRangeMargin = 1.0e-3f;

        /// @brief 深さの下限（log2 に 0 以下の値を渡さない。HLSL の LIGHT_CLUSTER_MIN_DEPTH（LightClusters.hlsli）と同じ値。変えたら、同じコミットで両方を直す）。
        constexpr float kMinClusterDepth = 1.0e-6f;

        /// @brief 遠い面を投影の行列から読めない視点（遠い面 ÷ 近い面がとても大きい）の、遠い面の深さ（m）。「どこまでも遠い」の代わりの、有限の大きい値
        ///        （奥の切り方の計算（÷ 手前の端。手前の端は kLightClusterNearDepth 以上）と log2 が、あふれない大きさ）。
        constexpr float kUnboundedFarDepth = 1.0e30f;

        /// @brief 画面の端の外と見る、クリップ空間の x ÷ w と y ÷ w の絶対値（1 に、誤差の分を足した値）。
        constexpr float kOutsideScreenLimit = 1.0f + 1.0e-3f;

        /// @brief 値を 0〜count − 1 の箱の番号にする（小数は切り捨て。NaN と負の値は 0、大きい値は count − 1。HLSL の clamp してから uint にする形と同じ）。
        [[nodiscard]] std::uint32_t ToClusterCoordinate(float value, std::uint32_t count) {
            const float clamped = std::clamp(value, 0.0f, static_cast<float>(count - 1));
            return value == value ? static_cast<std::uint32_t>(clamped) : 0u; // NaN は、自分と等しくない
        }

        /// @brief ビューの深さの log2（深さは kMinClusterDepth で下を止める。奥の番号の元の値 = この値 × m_depthScale + m_depthBias）。
        [[nodiscard]] float ComputeDepthLog(float depth) { return std::log2(std::max(depth, kMinClusterDepth)); }

        /// @brief 原点（カメラ）から、平面の上の円（中心 (side, depth)、半径 radius。球を「横か縦の軸」と「奥の軸」の面に映した円）へ引いた 2 本の接線の傾き
        ///        （side ÷ depth）の、小さい方と大きい方。円のうち、カメラの面より前（depth > 0）にある所の、傾きの範囲になる。
        /// @return カメラが円の中（か上）にあれば false（呼ぶ側は、その軸の全部にする）。接線が、カメラの面より後ろへ回る側は、±inf
        /// @note   中心の向きの角を θ（tan θ = side ÷ depth）、接線と中心の向きの角を α（sin α = radius ÷ 距離）とすると、接線の向きは θ ± α。
        ///         向き（sin(θ ± α), cos(θ ± α)）に 距離² を掛けると、(side × s ± depth × radius, depth × s ∓ side × radius)（s = √(距離² − 半径²)）。
        ///         奥の成分が 0 以下の接線は、カメラの面より後ろを向く（その側は、円がカメラの面をまたぐので、傾きに限りが無い）
        [[nodiscard]] bool TryComputeTangentSlopes(float side, float depth, float radius, float& outMinSlope, float& outMaxSlope) {
            const float distanceSquared = side * side + depth * depth;
            const float tangentLengthSquared = distanceSquared - radius * radius;
            if (!(tangentLengthSquared > 0.0f)) {
                return false; // カメラが円の中か上（NaN もこちら）
            }
            const float tangentLength = std::sqrt(tangentLengthSquared);
            const float maxSide = side * tangentLength + depth * radius;
            const float maxDepth = depth * tangentLength - side * radius;
            const float minSide = side * tangentLength - depth * radius;
            const float minDepth = depth * tangentLength + side * radius;
            outMaxSlope = maxDepth > 0.0f ? maxSide / maxDepth : std::numeric_limits<float>::infinity();
            outMinSlope = minDepth > 0.0f ? minSide / minDepth : -std::numeric_limits<float>::infinity();
            return true;
        }

        /// @brief 奥の番号の式の 2 つの値を、深さ nearDepth〜farDepth を同じ比で奥の数に分ける形に置く。分けられない範囲（比が 1 以下か、有限でない）は、
        ///        奥を 1 枚として扱う（掛け算の値を 0 にする）。
        void SetDepthSliceRange(LightClusterGrid& grid, float nearDepth, float farDepth) {
            grid.m_sliceNearDepth = nearDepth;
            grid.m_sliceFarDepth = farDepth;
            grid.m_depthScale = 0.0f;
            grid.m_depthBias = 0.0f;
            const float depthRatioLog = std::log2(farDepth / nearDepth);
            if (std::isfinite(depthRatioLog) && depthRatioLog > 0.0f) {
                grid.m_depthScale = static_cast<float>(grid.m_countZ) / depthRatioLog;
                grid.m_depthBias = -std::log2(nearDepth) * grid.m_depthScale;
            }
        }

        /// @brief 光 1 個の、箱の範囲に入る箱の数（光の番号の列に足す長さ）。
        [[nodiscard]] std::uint64_t GetRangeIndexCount(const LightClusterGrid& grid, const LightClusterLists::Range& range) {
            const std::uint64_t fullSliceCount = static_cast<std::uint64_t>(grid.m_countX) * grid.m_countY;
            const std::uint64_t boxSliceCount = static_cast<std::uint64_t>(range.m_maxX - range.m_minX + 1) * static_cast<std::uint64_t>(range.m_maxY - range.m_minY + 1);
            const std::uint64_t sliceCount = static_cast<std::uint64_t>(range.m_maxZ - range.m_minZ + 1);
            // 奥の 0 枚目を横と縦の全部にする光（奥の範囲は 0 枚目から始まる）は、0 枚目が全部、残りの枚が範囲の箱
            return range.m_isNearSliceFull ? fullSliceCount + boxSliceCount * (sliceCount - 1) : boxSliceCount * sliceCount;
        }

        /// @brief 光ごとの広がり（格子によらない値）を、今の格子の箱の範囲に直す。
        /// @return 光の番号の列の長さの合計（上限と比べる前の値）
        [[nodiscard]] std::uint64_t ComputeClusterRanges(const LightClusterGrid& grid, std::span<const LightClusterLists::Extent> extents, std::vector<LightClusterLists::Range>& ranges) {
            const float countX = static_cast<float>(grid.m_countX);
            const float countY = static_cast<float>(grid.m_countY);
            std::uint64_t totalIndexCount = 0;
            for (std::size_t lightIndex = 0; lightIndex < extents.size(); ++lightIndex) {
                const LightClusterLists::Extent& extent = extents[lightIndex];
                LightClusterLists::Range& range = ranges[lightIndex];
                range = LightClusterLists::Range{};
                range.m_isUsed = extent.m_isUsed;
                range.m_isNearSliceFull = extent.m_isNearSliceFull;
                range.m_surfaceDistance = extent.m_surfaceDistance;
                if (!extent.m_isUsed) {
                    continue;
                }
                // 既定は全部の箱（中心か半径が有限でない球は、このまま）
                range.m_maxX = static_cast<std::uint16_t>(grid.m_countX - 1);
                range.m_maxY = static_cast<std::uint16_t>(grid.m_countY - 1);
                range.m_maxZ = static_cast<std::uint16_t>(grid.m_countZ - 1);
                if (!extent.m_isWholeGrid) {
                    // 横（クリップ空間の x ÷ w。画面の左が 0）と、縦（y ÷ w は上が +、箱は上が 0 なので、上下を入れ替える）。±inf は、端の箱に収まる
                    range.m_minX = static_cast<std::uint16_t>(ToClusterCoordinate((extent.m_minNdcX * 0.5f + 0.5f) * countX - kClusterRangeMargin, grid.m_countX));
                    range.m_maxX = static_cast<std::uint16_t>(ToClusterCoordinate((extent.m_maxNdcX * 0.5f + 0.5f) * countX + kClusterRangeMargin, grid.m_countX));
                    range.m_minY = static_cast<std::uint16_t>(ToClusterCoordinate((0.5f - extent.m_maxNdcY * 0.5f) * countY - kClusterRangeMargin, grid.m_countY));
                    range.m_maxY = static_cast<std::uint16_t>(ToClusterCoordinate((0.5f - extent.m_minNdcY * 0.5f) * countY + kClusterRangeMargin, grid.m_countY));
                    if (extent.m_isNearSliceOnly) {
                        range.m_maxZ = 0;
                    }
                    else {
                        range.m_minZ = static_cast<std::uint16_t>(ToClusterCoordinate(extent.m_minDepthLog * grid.m_depthScale + grid.m_depthBias - kClusterRangeMargin, grid.m_countZ));
                        range.m_maxZ = static_cast<std::uint16_t>(ToClusterCoordinate(extent.m_maxDepthLog * grid.m_depthScale + grid.m_depthBias + kClusterRangeMargin, grid.m_countZ));
                    }
                }
                totalIndexCount += GetRangeIndexCount(grid, range);
            }
            return totalIndexCount;
        }
    } // namespace

    std::optional<LightClusterGrid> TryMakeLightClusterGrid(const RenderView& view) {
        const Matrix& projection = view.m_projection;
        // 透視投影（左手系、深度 0〜1）の形: 行 0 は (sx, 0, 0, 0)、行 1 は (0, sy, 0, 0)、行 2 は (0, 0, a, 1)、行 3 は (0, 0, b, 0)。
        // この形なら、クリップ空間の w がビューの深さ、x ÷ w が sx × (ビューの x ÷ 深さ) になる
        const float scaleX = projection.Get(0, 0);
        const float scaleY = projection.Get(1, 1);
        const float a = projection.Get(2, 2);
        const float b = projection.Get(3, 2);
        const bool isPerspective = projection.Get(0, 1) == 0.0f && projection.Get(0, 2) == 0.0f && projection.Get(0, 3) == 0.0f && projection.Get(1, 0) == 0.0f &&
            projection.Get(1, 2) == 0.0f && projection.Get(1, 3) == 0.0f && projection.Get(2, 0) == 0.0f && projection.Get(2, 1) == 0.0f &&
            projection.Get(2, 3) == 1.0f && projection.Get(3, 0) == 0.0f && projection.Get(3, 1) == 0.0f && projection.Get(3, 3) == 0.0f;
        if (!isPerspective || !(scaleX > 0.0f) || !(scaleY > 0.0f) || !std::isfinite(scaleX) || !std::isfinite(scaleY)) {
            return std::nullopt;
        }
        // 遠い面の深さ（深度が 1 になる深さ。a × z + b = z から z = b ÷ (1 − a)）。遠い面 ÷ 近い面がとても大きい投影（約 1.7e7 以上）は、a が 1 に丸まって
        // 割れないので、遠い面を「どこまでも遠い」として扱う（箱を使わない形に落とさない。奥の切り方は、FitLightClusterDepthRange が光に合わせる）
        float farDepth = b / (1.0f - a);
        if (a == 1.0f && b < 0.0f && std::isfinite(b)) {
            farDepth = kUnboundedFarDepth;
        }
        if (!std::isfinite(farDepth) || !(farDepth > 0.0f)) {
            return std::nullopt;
        }
        LightClusterGrid grid;
        grid.m_projectionScaleX = scaleX;
        grid.m_projectionScaleY = scaleY;
        grid.m_farDepth = farDepth;
        // kLightClusterNearDepth から遠い面までを、同じ比で奥の数に分ける（遠い面が近すぎて分けられない視点は、奥を 1 枚として扱う）。見えている光に
        // 合わせて狭めるのは、FitLightClusterDepthRange
        SetDepthSliceRange(grid, kLightClusterNearDepth, farDepth);
        return grid;
    }

    void FitLightClusterDepthRange(LightClusterGrid& grid, const RenderView& view, std::span<const PunctualLightBounds> bounds) {
        // 光のある深さの範囲（球の手前の端の一番近い値と、奥の端の一番遠い値）
        float minDepth = std::numeric_limits<float>::infinity();
        float maxDepth = 0.0f;
        for (const PunctualLightBounds& bound : bounds) {
            const float depth = view.m_view.TransformPoint(bound.m_center).z;
            const float radius = bound.m_radius;
            // 範囲が無限の光（全部の箱に入る）と、カメラの面より後ろにしか無い球（0 枚目にだけ入る）は、切り方を決めるのに使わない
            if (!std::isfinite(depth) || !std::isfinite(radius) || !(depth + radius > 0.0f)) {
                continue;
            }
            minDepth = std::min(minDepth, depth - radius);
            maxDepth = std::max(maxDepth, depth + radius);
        }
        if (!(maxDepth > 0.0f)) {
            return; // 数える球が無い
        }
        // 手前の端は kLightClusterNearDepth より近くしない（カメラを包む光があっても、0 枚目が薄くなりすぎない）。奥の端は遠い面より遠くせず、
        // 範囲の比が下限より小さければ広げる（遠い面を超えてもよい。超えた分の枚は、使われないだけ）
        const float nearDepth = std::max(minDepth, kLightClusterNearDepth);
        const float farDepth = std::max(std::min(maxDepth, grid.m_farDepth), nearDepth * kLightClusterMinDepthRatio);
        SetDepthSliceRange(grid, nearDepth, farDepth);
    }

    bool TryCoarsenLightClusterGrid(LightClusterGrid& grid) {
        const std::uint32_t maxCountXY = std::max(grid.m_countX, grid.m_countY);
        if (grid.m_countZ > 1 && grid.m_countZ >= maxCountXY) {
            grid.m_countZ = (grid.m_countZ + 1) / 2;
            SetDepthSliceRange(grid, grid.m_sliceNearDepth, grid.m_sliceFarDepth); // 同じ深さの範囲を、少ない枚に分け直す
            return true;
        }
        if (maxCountXY > 1) {
            grid.m_countX = (grid.m_countX + 1) / 2;
            grid.m_countY = (grid.m_countY + 1) / 2;
            return true;
        }
        return false;
    }

    std::uint32_t ComputeLightClusterIndex(const LightClusterGrid& grid, const Matrix& viewProjection, const Vector3& worldPosition) {
        // クリップ空間の位置（行ベクトル × 行列。成分 j は「点 × 列 j」）
        const auto clip = [&viewProjection, &worldPosition](int column) {
            return worldPosition.x * viewProjection.Get(0, column) + worldPosition.y * viewProjection.Get(1, column) + worldPosition.z * viewProjection.Get(2, column) +
                viewProjection.Get(3, column);
        };
        // w が NaN のときも、HLSL の max（数の方を返す）と同じ値にする（std::max は、1 つ目の引数が NaN だと NaN を返す）
        const float clipW = clip(3);
        const float depth = clipW > kMinClusterDepth ? clipW : kMinClusterDepth;
        const float u = (clip(0) / depth) * 0.5f + 0.5f;
        const float v = 0.5f - (clip(1) / depth) * 0.5f;
        const std::uint32_t x = ToClusterCoordinate(u * static_cast<float>(grid.m_countX), grid.m_countX);
        const std::uint32_t y = ToClusterCoordinate(v * static_cast<float>(grid.m_countY), grid.m_countY);
        const std::uint32_t z = ToClusterCoordinate(std::log2(depth) * grid.m_depthScale + grid.m_depthBias, grid.m_countZ);
        return x + grid.m_countX * (y + grid.m_countY * z);
    }

    void BuildLightClusterLists(LightClusterGrid& grid, const RenderView& view, std::span<const PunctualLightBounds> bounds, std::uint32_t maxIndexCount, LightClusterLists& outLists) {
        ENGINE_ASSERT(grid.m_countX > 0 && grid.m_countY > 0 && grid.m_countZ > 0 && grid.m_countX <= 0xFFFFu && grid.m_countY <= 0xFFFFu && grid.m_countZ <= 0xFFFFu, "The cluster grid is out of range.");
        ENGINE_ASSERT(maxIndexCount <= kLightClusterOffsetMask, "maxIndexCount does not fit in the cluster table.");
        ENGINE_ASSERT(bounds.size() <= (0xFFFFFFFFu >> kLightClusterCountShift), "Too many visible lights for the cluster table.");
        const std::size_t lightCount = bounds.size();
        outLists.m_indices.clear();
        outLists.m_extents.assign(lightCount, LightClusterLists::Extent{});
        outLists.m_ranges.assign(lightCount, LightClusterLists::Range{});
        outLists.m_order.clear();
        outLists.m_maxCountPerCluster = 0;
        outLists.m_droppedLightCount = 0;

        // 光ごとの広がり（格子の数によらない値。格子を粗くして作り直すときも、ここは 1 回だけ）
        constexpr float infinity = std::numeric_limits<float>::infinity();
        for (std::size_t lightIndex = 0; lightIndex < lightCount; ++lightIndex) {
            LightClusterLists::Extent& extent = outLists.m_extents[lightIndex];
            const Vector3 center = view.m_view.TransformPoint(bounds[lightIndex].m_center);
            const float radius = bounds[lightIndex].m_radius;
            extent.m_isUsed = true;
            if (!(std::isfinite(center.x) && std::isfinite(center.y) && std::isfinite(center.z) && std::isfinite(radius))) {
                // 中心か半径が有限でない球（範囲が無限の光）は、比べが成り立たないので、全部の箱に入れる
                extent.m_isWholeGrid = true;
                continue;
            }
            extent.m_surfaceDistance = std::max(center.Length() - radius, 0.0f);
            // カメラの面より後ろ（ビューの深さが 0 以下）へ届く球は、奥の 0 枚目の、横と縦の全部の箱に入れる。位置がカメラの面より後ろの画素
            // （MSAA の縁の画素で、三角形の外へ延ばしたワールドの位置がカメラの後ろへ出た物。物の輪郭で起きる）は、シェーダーが、奥の 0 枚目の、
            // 横と縦は端に収めた箱を引く（どの箱になるかは決まらない）。その位置にもこの光は届くので、入れておかないと、全部回した絵と食い違う
            extent.m_isNearSliceFull = !(center.z - radius > 0.0f);
            // 既定は、横と縦の全部（カメラが球の中にある軸は、このまま）
            extent.m_minNdcX = -infinity;
            extent.m_maxNdcX = infinity;
            extent.m_minNdcY = -infinity;
            extent.m_maxNdcY = infinity;
            if (!(center.z + radius > 0.0f)) {
                // カメラの面より後ろにしか無い球は、0 枚目だけ（視錐台で絞った後の光には無い形。直に渡された球のための守り）
                extent.m_isNearSliceOnly = true;
                continue;
            }
            // 奥の範囲
            extent.m_minDepthLog = ComputeDepthLog(center.z - radius);
            extent.m_maxDepthLog = ComputeDepthLog(center.z + radius);
            // 横の範囲（クリップ空間の x ÷ w = 投影の (0, 0) × 傾き）
            float minSlope = 0.0f;
            float maxSlope = 0.0f;
            bool isOffScreen = false; // カメラの面より前に出ている所が、画面の外にあるか
            if (TryComputeTangentSlopes(center.x, center.z, radius, minSlope, maxSlope)) {
                extent.m_minNdcX = minSlope * grid.m_projectionScaleX;
                extent.m_maxNdcX = maxSlope * grid.m_projectionScaleX;
                isOffScreen = extent.m_minNdcX > kOutsideScreenLimit || extent.m_maxNdcX < -kOutsideScreenLimit; // 画面の左右の外
            }
            // 縦の範囲（クリップ空間の y ÷ w = 投影の (1, 1) × 傾き）
            if (TryComputeTangentSlopes(center.y, center.z, radius, minSlope, maxSlope)) {
                extent.m_minNdcY = minSlope * grid.m_projectionScaleY;
                extent.m_maxNdcY = maxSlope * grid.m_projectionScaleY;
                isOffScreen = isOffScreen || extent.m_minNdcY > kOutsideScreenLimit || extent.m_maxNdcY < -kOutsideScreenLimit; // 画面の上下の外
            }
            if (isOffScreen) {
                // 前に出ている所が画面の外の球は、画面の中の位置（カメラの面より前）には届かない。カメラの面より後ろへ届く球だけ、0 枚目に入れる
                // （画面の外で、カメラの面より前の位置は、守る決まりの外。LightClusterGrid.h）
                extent.m_isUsed = extent.m_isNearSliceFull;
                extent.m_isNearSliceOnly = true;
            }
        }

        // 光ごとの箱の範囲。列の長さが上限を超えるなら、光を外す前に、格子を粗くして作り直す（入るか、1 × 1 × 1 になるまで）
        std::uint64_t totalIndexCount = ComputeClusterRanges(grid, outLists.m_extents, outLists.m_ranges);
        while (totalIndexCount > maxIndexCount && TryCoarsenLightClusterGrid(grid)) {
            totalIndexCount = ComputeClusterRanges(grid, outLists.m_extents, outLists.m_ranges);
        }
        const std::uint32_t clusterCount = grid.GetClusterCount();
        outLists.m_table.assign(clusterCount, 0u);
        outLists.m_cursors.assign(clusterCount, 0u);

        // 列の長さが上限を超えたら、カメラに近い光（同じなら番号の小さい光）から先に入れ、入らなかった光は丸ごと外す
        if (totalIndexCount > maxIndexCount) {
            outLists.m_order.reserve(lightCount);
            for (std::size_t lightIndex = 0; lightIndex < lightCount; ++lightIndex) {
                if (outLists.m_ranges[lightIndex].m_isUsed) {
                    outLists.m_order.push_back(static_cast<std::uint32_t>(lightIndex));
                }
            }
            std::sort(outLists.m_order.begin(), outLists.m_order.end(), [&ranges = outLists.m_ranges](std::uint32_t lhs, std::uint32_t rhs) {
                const float lhsDistance = ranges[lhs].m_surfaceDistance;
                const float rhsDistance = ranges[rhs].m_surfaceDistance;
                return lhsDistance < rhsDistance || (lhsDistance == rhsDistance && lhs < rhs);
            });
            std::uint64_t usedIndexCount = 0;
            bool isFull = false;
            for (const std::uint32_t lightIndex : outLists.m_order) {
                LightClusterLists::Range& range = outLists.m_ranges[lightIndex];
                const std::uint64_t indexCount = GetRangeIndexCount(grid, range);
                // 1 つ入らなかったら、それより遠い光は全部外す（遠い小さい光だけが残って、近い大きい光が欠ける形にしない）
                if (isFull || usedIndexCount + indexCount > maxIndexCount) {
                    isFull = true;
                    range.m_isUsed = false;
                    ++outLists.m_droppedLightCount;
                    continue;
                }
                usedIndexCount += indexCount;
            }
            totalIndexCount = usedIndexCount;
        }

        // 箱ごとの数を数える
        const auto forEachCluster = [&grid](const LightClusterLists::Range& range, const auto& function) {
            for (std::uint32_t z = range.m_minZ; z <= range.m_maxZ; ++z) {
                // 奥の 0 枚目を横と縦の全部にする光は、0 枚目だけ、範囲の代わりに全部の箱
                const bool isFullSlice = range.m_isNearSliceFull && z == 0;
                const std::uint32_t minX = isFullSlice ? 0u : range.m_minX;
                const std::uint32_t maxX = isFullSlice ? grid.m_countX - 1 : range.m_maxX;
                const std::uint32_t minY = isFullSlice ? 0u : range.m_minY;
                const std::uint32_t maxY = isFullSlice ? grid.m_countY - 1 : range.m_maxY;
                for (std::uint32_t y = minY; y <= maxY; ++y) {
                    const std::uint32_t rowStart = grid.m_countX * (y + grid.m_countY * z);
                    for (std::uint32_t x = minX; x <= maxX; ++x) {
                        function(rowStart + x);
                    }
                }
            }
        };
        for (const LightClusterLists::Range& range : outLists.m_ranges) {
            if (range.m_isUsed) {
                forEachCluster(range, [&counts = outLists.m_cursors](std::uint32_t clusterIndex) { ++counts[clusterIndex]; });
            }
        }
        // 箱の表（列の頭の位置と数）を作り、m_cursors を「次に書く位置」に変える
        std::uint32_t offset = 0;
        for (std::uint32_t clusterIndex = 0; clusterIndex < clusterCount; ++clusterIndex) {
            const std::uint32_t count = outLists.m_cursors[clusterIndex];
            outLists.m_table[clusterIndex] = offset | (count << kLightClusterCountShift);
            outLists.m_cursors[clusterIndex] = offset;
            outLists.m_maxCountPerCluster = std::max(outLists.m_maxCountPerCluster, count);
            offset += count;
        }
        ENGINE_ASSERT(offset == totalIndexCount, "The cluster index count does not match.");
        // 光の番号を、番号の小さい順（登録の順）に、届く箱の列へ足す（箱の中の並びも、番号の小さい順になる）
        outLists.m_indices.resize(offset);
        for (std::size_t lightIndex = 0; lightIndex < lightCount; ++lightIndex) {
            const LightClusterLists::Range& range = outLists.m_ranges[lightIndex];
            if (range.m_isUsed) {
                forEachCluster(range, [&outLists, lightIndex](std::uint32_t clusterIndex) { outLists.m_indices[outLists.m_cursors[clusterIndex]++] = static_cast<std::uint32_t>(lightIndex); });
            }
        }
    }
} // namespace Engine
