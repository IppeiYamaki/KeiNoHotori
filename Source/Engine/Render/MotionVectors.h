#pragma once

#include <cstdint>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 視点 1 つ分の、前のフレームの view-projection の覚え（モーションベクトル。TAA の t1）。RenderSystem が視点ごとに持つ。
    struct MotionVectorViewHistory final {
        Matrix m_viewProjection;         ///< 前に描いたフレームの view-projection（ジッターの無い行列）
        std::uint64_t m_frameNumber = 0; ///< 前に描いたフレームの番号（Time::GetFrameCount）
        int m_width = 0;                 ///< 前に描いたときの出力の幅（画素）
        int m_height = 0;                ///< 前に描いたときの出力の高さ（画素）
        bool m_isValid = false;          ///< 覚えがあるか
    };

    /// @brief このフレームの「前のフレームの view-projection」を選ぶ。
    /// @param history        視点の覚え
    /// @param viewProjection このフレームの view-projection
    /// @param frameNumber    このフレームの番号
    /// @param width          このフレームの出力の幅（画素）
    /// @param height         このフレームの出力の高さ（画素）
    /// @return 覚えが 1 つ前のフレームの物で、出力の大きさが同じなら、覚えの行列。そうでなければ（最初のフレーム、描かなかったフレームの後、大きさが変わった）、
    ///         このフレームの行列（カメラの動きが 0 になる）
    [[nodiscard]] Matrix SelectPreviousViewProjection(const MotionVectorViewHistory& history, const Matrix& viewProjection, std::uint64_t frameNumber, int width, int height);

    /// @brief このフレームの view-projection を、次のフレームのために覚える。
    void RememberViewProjection(MotionVectorViewHistory& history, const Matrix& viewProjection, std::uint64_t frameNumber, int width, int height);

    /// @brief ワールドの点を、画面の UV（左上 0、右下 1）に写す（行ベクトル × 行列。w で割る）。
    /// @param outIsInFront nullptr でなければ、点がカメラの前（w > 0）かを入れる
    [[nodiscard]] Vector2 ProjectWorldToUv(const Vector3& world, const Matrix& viewProjection, bool* outIsInFront = nullptr);

    /// @brief モーションベクトル（画面の UV の差。今 − 前）。MotionVectorPass のシェーダーと同じ式（MotionVector.hlsli）。
    /// @param currentWorld   今のフレームのワールドの位置
    /// @param previousWorld  前のフレームのワールドの位置（動かない点は currentWorld と同じ）
    /// @return 点が今か前のカメラの後ろなら 0
    [[nodiscard]] Vector2 ComputeMotionVectorUv(const Vector3& currentWorld, const Vector3& previousWorld, const Matrix& viewProjection, const Matrix& previousViewProjection);
} // namespace Engine
