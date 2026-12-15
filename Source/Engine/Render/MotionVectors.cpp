#include "Engine/Render/MotionVectors.h"

namespace Engine {
    Matrix SelectPreviousViewProjection(const MotionVectorViewHistory& history, const Matrix& viewProjection, std::uint64_t frameNumber, int width, int height) {
        const bool isContinuous = history.m_isValid && history.m_frameNumber + 1 == frameNumber && history.m_width == width && history.m_height == height;
        return isContinuous ? history.m_viewProjection : viewProjection;
    }

    void RememberViewProjection(MotionVectorViewHistory& history, const Matrix& viewProjection, std::uint64_t frameNumber, int width, int height) {
        history.m_viewProjection = viewProjection;
        history.m_frameNumber = frameNumber;
        history.m_width = width;
        history.m_height = height;
        history.m_isValid = true;
    }

    Vector2 ProjectWorldToUv(const Vector3& world, const Matrix& viewProjection, bool* outIsInFront) {
        // 行ベクトル [x y z 1] × 行列（HLSL の mul(float4(p, 1), m) と同じ）
        const auto column = [&](int c) {
            return world.x * viewProjection.Get(0, c) + world.y * viewProjection.Get(1, c) + world.z * viewProjection.Get(2, c) + viewProjection.Get(3, c);
        };
        const float clipX = column(0);
        const float clipY = column(1);
        const float clipW = column(3);
        const bool isInFront = clipW > 0.0f;
        if (outIsInFront != nullptr) {
            *outIsInFront = isInFront;
        }
        if (!isInFront) {
            return Vector2(0.5f, 0.5f);
        }
        // クリップの xy（-1〜1。y は上が +）を UV（y は下が +）へ
        return Vector2(clipX / clipW * 0.5f + 0.5f, -clipY / clipW * 0.5f + 0.5f);
    }

    Vector2 ComputeMotionVectorUv(const Vector3& currentWorld, const Vector3& previousWorld, const Matrix& viewProjection, const Matrix& previousViewProjection) {
        bool isCurrentInFront = false;
        bool isPreviousInFront = false;
        const Vector2 current = ProjectWorldToUv(currentWorld, viewProjection, &isCurrentInFront);
        const Vector2 previous = ProjectWorldToUv(previousWorld, previousViewProjection, &isPreviousInFront);
        if (!isCurrentInFront || !isPreviousInFront) {
            return Vector2(0.0f, 0.0f);
        }
        return Vector2(current.x - previous.x, current.y - previous.y);
    }
} // namespace Engine
