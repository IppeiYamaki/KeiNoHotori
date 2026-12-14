#include "Engine/Graphics/Water/WaterfallShape.h"

#include <algorithm>
#include <cmath>

#include "Engine/Graphics/Terrain/RiverPath.h"
#include "Engine/Utility/Math/FiniteChecks.h"

namespace Engine {
    namespace {
        /// @brief 水平に直した向き（長さが 0 に近ければ std::nullopt）。
        [[nodiscard]] std::optional<Vector3> TryHorizontalDirection(const Vector3& value) {
            const Vector3 flat(value.x, 0.0f, value.z);
            const float length = flat.Length();
            if (!(length > 1.0e-4f)) {
                return std::nullopt;
            }
            return flat / length;
        }
    } // namespace

    std::optional<WaterfallShape> TryComputeWaterfallShape(const WaterfallDesc& desc) {
        if (!IsFinite(desc.m_lipStart) || !IsFinite(desc.m_lipEnd) || !IsFinite(desc.m_direction) || !std::isfinite(desc.m_poolHeight)) {
            return std::nullopt;
        }
        const Vector3 line = desc.m_lipEnd - desc.m_lipStart;
        const Vector3 flatLine(line.x, 0.0f, line.z);
        const float width = flatLine.Length();
        if (!(width >= kWaterfallMinWidth)) {
            return std::nullopt;
        }
        WaterfallShape shape;
        shape.m_lipCenter = (desc.m_lipStart + desc.m_lipEnd) * 0.5f;
        shape.m_across = flatLine / width;
        shape.m_halfWidth = width * 0.5f;
        if (desc.m_direction == Vector3::Zero()) {
            shape.m_forward = shape.m_across.Cross(Vector3::Up());
        }
        else {
            const std::optional<Vector3> forward = TryHorizontalDirection(desc.m_direction);
            if (!forward) {
                return std::nullopt;
            }
            shape.m_forward = *forward;
        }
        shape.m_drop = shape.m_lipCenter.y - desc.m_poolHeight;
        if (!(shape.m_drop >= kWaterfallMinDrop)) {
            return std::nullopt;
        }
        shape.m_amount = std::isfinite(desc.m_amount) ? std::clamp(desc.m_amount, 0.0f, 1.0f) : 0.0f;
        shape.m_launchSpeed = kWaterfallMinLaunchSpeed + (kWaterfallMaxLaunchSpeed - kWaterfallMinLaunchSpeed) * shape.m_amount;
        shape.m_fallTime = std::sqrt(2.0f * shape.m_drop / kWaterfallGravity);
        shape.m_bottomSpread = shape.m_drop * kWaterfallSpreadPerMeter * (0.5f + 0.5f * shape.m_amount);
        shape.m_impactSpeed = kWaterfallGravity * shape.m_fallTime;
        return shape;
    }

    Vector3 EvaluateWaterfallPoint(const WaterfallShape& shape, float across, float fraction) {
        const float t = std::clamp(fraction, 0.0f, 1.0f) * shape.m_fallTime;
        const float ratio = shape.m_fallTime > 0.0f ? t / shape.m_fallTime : 0.0f;
        const float halfWidth = shape.m_halfWidth + shape.m_bottomSpread * ratio * ratio;
        return shape.m_lipCenter + shape.m_across * (halfWidth * std::clamp(across, -1.0f, 1.0f)) + shape.m_forward * (shape.m_launchSpeed * t) -
            Vector3::Up() * (0.5f * kWaterfallGravity * t * t);
    }

    Vector3 GetWaterfallImpactCenter(const WaterfallShape& shape) { return EvaluateWaterfallPoint(shape, 0.0f, 1.0f); }

    float GetWaterfallImpactHalfWidth(const WaterfallShape& shape) { return shape.m_halfWidth + shape.m_bottomSpread; }

    std::vector<WaterfallDesc> MakeWaterfallsFromRivers(std::span<const RiverPath> rivers, float amount) {
        std::vector<WaterfallDesc> result;
        for (const RiverPath& river : rivers) {
            const std::span<const RiverPathPoint> points = river.GetPoints();
            for (std::size_t index = 0; index + 1 < points.size(); ++index) {
                const RiverPathPoint& lip = points[index];
                const RiverPathPoint& pool = points[index + 1];
                if (!lip.m_isWaterfall || lip.m_position.y - pool.m_position.y < kWaterfallMinDrop) {
                    continue;
                }
                const std::optional<Vector3> forward = TryHorizontalDirection(pool.m_position - lip.m_position);
                if (!forward) {
                    continue;
                }
                // 線の向きは、Cross(上) が落ちる向きになる向き（WaterfallShape の既定と同じ）
                const Vector3 across = Vector3::Up().Cross(*forward);
                WaterfallDesc desc;
                desc.m_lipStart = lip.m_position - across * (lip.m_width * 0.5f);
                desc.m_lipEnd = lip.m_position + across * (lip.m_width * 0.5f);
                desc.m_direction = *forward;
                desc.m_poolHeight = pool.m_position.y;
                desc.m_amount = amount;
                result.push_back(desc);
            }
        }
        return result;
    }
} // namespace Engine
