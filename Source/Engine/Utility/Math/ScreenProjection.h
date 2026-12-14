#pragma once

#include <optional>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief ワールドの点を画面へ写した結果（TryProjectToScreen）。
    struct ScreenPoint final {
        Vector2 m_position;   ///< 画面の点（画素。左上が原点、y は下向き。画面の外のこともある）
        float m_depth = 0.0f; ///< クリップの w（透視投影ではビューの空間の z。カメラの前が正）。TryGetWorldLengthPerPixel に渡す
    };

    /// @brief ワールドの点を画面の点へ写す（Ray::TryFromScreenPoint の逆）。
    /// @param worldPoint ワールドの点
    /// @param screenSize 画面の大きさ（画素。ビューポートの大きさ）
    /// @param view       ビューの行列（CameraComponent::BuildView の m_view）
    /// @param projection 射影の行列（同じ m_projection。左手系で深度 0〜1）
    /// @return 写した点と深さ。画面の大きさが 0 以下か有限でない、値が有限でない、クリップの w が Math::kEpsilon 以下（カメラの面か、その後ろ）のときは
    ///         std::nullopt
    /// @note  近い面より手前（0 < 深さ < near）の点も写す。画面の外の点もそのまま返す（呼ぶ側が見る）。
    ///        Matrix::TransformPoint はいつも w で割るので、カメラの後ろの点が裏返って写る。ここではクリップの w を先に見て、後ろの点を外す。
    [[nodiscard]] std::optional<ScreenPoint> TryProjectToScreen(const Vector3& worldPoint, const Vector2& screenSize, const Matrix& view, const Matrix& projection);

    /// @brief 深さ depth の所で、画面の 1 画素がワールドで何 m になるか（2 · depth / (projection(1,1) · screenHeight)）。
    /// @param depth        クリップの w（TryProjectToScreen の m_depth）
    /// @param projection   射影の行列（(1,1) は、透視投影では 1 / tan(縦の画角 / 2)）
    /// @param screenHeight 画面の高さ（画素）
    /// @return 1 画素の長さ（m）。深さか画面の高さが 0 以下、projection(1,1) が 0 以下、値が有限でないときは std::nullopt
    /// @note  画面の上でいつも同じ大きさに見せる物（ギズモ）の、ワールドの長さを決めるのに使う（RenderSystem の g_pixelSizePerDepth と同じ式）。
    [[nodiscard]] std::optional<float> TryGetWorldLengthPerPixel(float depth, const Matrix& projection, float screenHeight);
} // namespace Engine
