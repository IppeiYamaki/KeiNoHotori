#include "Engine/Render/DebugDraw.h"

#if ENGINE_DEBUG_TOOLS

#include <cmath>
#include <format>
#include <initializer_list>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief 線分やベクトルの長さを 0 とみなす値。
        constexpr float kMinLength = 1.0e-12f;

        constexpr Vector4 kAxisXColor(1.0f, 0.0f, 0.0f, 1.0f);
        constexpr Vector4 kAxisYColor(0.0f, 1.0f, 0.0f, 1.0f);
        constexpr Vector4 kAxisZColor(0.0f, 0.0f, 1.0f, 1.0f);
    } // namespace

    void DebugDraw::Line(const Vector3& start, const Vector3& end, const Vector4& color) {
        if (!m_isEnabled) {
            return;
        }
        if (m_lines.size() >= kMaxLineCount) {
            if (!m_hasWarnedOverflow) {
                ENGINE_LOG_WARN(std::format("DebugDraw can hold up to {} lines per frame. Extra lines are dropped.", kMaxLineCount));
                m_hasWarnedOverflow = true;
            }
            return;
        }
        m_lines.push_back(DebugLine{ start, end, color });
    }

    void DebugDraw::Ray(const Vector3& origin, const Vector3& direction, const Vector4& color) { Line(origin, origin + direction, color); }

    void DebugDraw::Box(const Vector3& center, const Vector3& halfExtents, const Vector4& color) {
        std::array<Vector3, 8> corners;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            corners[i] = center + Vector3((i & 1u) != 0 ? halfExtents.x : -halfExtents.x, (i & 2u) != 0 ? halfExtents.y : -halfExtents.y, (i & 4u) != 0 ? halfExtents.z : -halfExtents.z);
        }
        AddBoxEdges(corners, color);
    }

    void DebugDraw::Box(const Matrix& transform, const Vector4& color) {
        std::array<Vector3, 8> corners;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            corners[i] = transform.TransformPoint(Vector3((i & 1u) != 0 ? 0.5f : -0.5f, (i & 2u) != 0 ? 0.5f : -0.5f, (i & 4u) != 0 ? 0.5f : -0.5f));
        }
        AddBoxEdges(corners, color);
    }

    void DebugDraw::Sphere(const Vector3& center, float radius, const Vector4& color) {
        AddCircle(center, Vector3::Right(), Vector3::Up(), radius, color);
        AddCircle(center, Vector3::Up(), Vector3::Forward(), radius, color);
        AddCircle(center, Vector3::Forward(), Vector3::Right(), radius, color);
    }

    void DebugDraw::Capsule(const Vector3& segmentStart, const Vector3& segmentEnd, float radius, const Vector4& color) {
        const Vector3 segment = segmentEnd - segmentStart;
        const float segmentLength = segment.Length();
        if (!(segmentLength > kMinLength) || !std::isfinite(segmentLength)) {
            Sphere((segmentStart + segmentEnd) * 0.5f, radius, color);
            return;
        }
        // 線分の向き axis と、それに直交する 2 つの向き（axis と平行でない向きとの外積から作る）
        const Vector3 axis = segment / segmentLength;
        const Vector3 helper = std::fabs(axis.y) < 0.9f ? Vector3::Up() : Vector3::Right();
        const Vector3 side = helper.Cross(axis).Normalized();
        const Vector3 otherSide = axis.Cross(side);

        AddCircle(segmentStart, side, otherSide, radius, color);
        AddCircle(segmentEnd, side, otherSide, radius, color);
        for (const Vector3& offset : { side * radius, side * -radius, otherSide * radius, otherSide * -radius }) {
            Line(segmentStart + offset, segmentEnd + offset, color);
        }
        // 両端の半球: 側面の線の続きから、線分の外側へ回る半円
        AddHalfCircle(segmentEnd, side, axis, radius, color);
        AddHalfCircle(segmentEnd, otherSide, axis, radius, color);
        AddHalfCircle(segmentStart, side, -axis, radius, color);
        AddHalfCircle(segmentStart, otherSide, -axis, radius, color);
    }

    void DebugDraw::Axis(const Matrix& transform, float length) {
        const Vector3 origin = transform.TransformPoint(Vector3::Zero());
        const std::array<Vector3, 3> directions = {
            transform.TransformDirection(Vector3::Right()),
            transform.TransformDirection(Vector3::Up()),
            transform.TransformDirection(Vector3::Forward()),
        };
        const std::array<Vector4, 3> colors = { kAxisXColor, kAxisYColor, kAxisZColor };
        for (std::size_t i = 0; i < directions.size(); ++i) {
            const float directionLength = directions[i].Length();
            if (directionLength > kMinLength && std::isfinite(directionLength)) {
                Ray(origin, directions[i] * (length / directionLength), colors[i]);
            }
        }
    }

    void DebugDraw::Grid(const Vector3& center, float size, int divisionCount, const Vector4& color) {
        const bool isValid = size > 0.0f && std::isfinite(size) && divisionCount >= 1;
        ENGINE_ASSERT(isValid, "Grid size must be positive and finite, and divisionCount must be 1 or more.");
        if (!isValid) {
            return;
        }
        const float halfSize = size * 0.5f;
        // offset の位置に、X に沿う線と Z に沿う線を 1 本ずつ積む
        const auto addLinePair = [&](float offset) {
            Line(center + Vector3(-halfSize, 0.0f, offset), center + Vector3(halfSize, 0.0f, offset), color);
            Line(center + Vector3(offset, 0.0f, -halfSize), center + Vector3(offset, 0.0f, halfSize), color);
        };
        for (int i = 0; i < divisionCount; ++i) {
            addLinePair(-halfSize + size * (static_cast<float>(i) / static_cast<float>(divisionCount)));
        }
        // 最後の線は端にちょうど置く（i <= divisionCount で回すと、divisionCount が int の最大値のときに i があふれる）
        addLinePair(halfSize);
    }

    void DebugDraw::SetEnabled(bool isEnabled) {
        m_isEnabled = isEnabled;
        if (!isEnabled) {
            Clear();
        }
    }

    void DebugDraw::Clear() { m_lines.clear(); }

    void DebugDraw::AddCircle(const Vector3& center, const Vector3& axisA, const Vector3& axisB, float radius, const Vector4& color) {
        Vector3 previous = center + axisA * radius;
        for (int i = 1; i <= kCircleSegmentCount; ++i) {
            const float angle = 2.0f * Math::kPi * static_cast<float>(i) / static_cast<float>(kCircleSegmentCount);
            // 最後の点は最初の点と同じ位置にする（丸めで円が閉じなくならないように）
            const Vector3 current = i == kCircleSegmentCount ? center + axisA * radius : center + (axisA * std::cos(angle) + axisB * std::sin(angle)) * radius;
            Line(previous, current, color);
            previous = current;
        }
    }

    void DebugDraw::AddHalfCircle(const Vector3& center, const Vector3& axisA, const Vector3& axisB, float radius, const Vector4& color) {
        Vector3 previous = center + axisA * radius;
        for (int i = 1; i <= kHalfCircleSegmentCount; ++i) {
            const float angle = Math::kPi * static_cast<float>(i) / static_cast<float>(kHalfCircleSegmentCount);
            // 最後の点は反対側の側面の線の端と同じ位置にする
            const Vector3 current = i == kHalfCircleSegmentCount ? center - axisA * radius : center + (axisA * std::cos(angle) + axisB * std::sin(angle)) * radius;
            Line(previous, current, color);
            previous = current;
        }
    }

    void DebugDraw::AddBoxEdges(const std::array<Vector3, 8>& corners, const Vector4& color) {
        // 添字の bit が 1 つだけ違う角どうしが、辺でつながる
        for (std::size_t i = 0; i < corners.size(); ++i) {
            for (const std::size_t bit : { std::size_t{ 1 }, std::size_t{ 2 }, std::size_t{ 4 } }) {
                if ((i & bit) == 0) {
                    Line(corners[i], corners[i | bit], color);
                }
            }
        }
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
