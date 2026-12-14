#pragma once

#include <optional>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 始点と、長さ 1 の向きを持つレイ（終わりの無い半直線）。
    /// @note  FW のコード（Hub の engine-math には入れていない。HUB-MOD-006）。向きの長さは作るときに 1 にするので、問い合わせ（PhysicsQuery）の距離は
    ///        いつもワールドの長さになる。届く距離はレイに持たず、問い合わせの引数にする。DebugDraw には同じ名前のメンバー関数 Ray があるので、
    ///        その中でこの型を使うときは Engine::Ray と書く。
    class Ray final {
    public:
        /// @brief 始点が原点で、+Z を向くレイ。
        Ray() = default;

        /// @param origin    始点（有限の値）
        /// @param direction 向き（長さ 1 でなくてよい。有限で、長さが Math::kEpsilon より大きい値。そうでなければアサートで止め、向きを 0 にして
        ///                  IsValid が false のレイにする。長さの 2 乗が float の範囲を超える大きな向きは、一番大きい成分で割ってから長さ 1 にする）
        Ray(const Vector3& origin, const Vector3& direction);

        /// @brief 画面の点からワールドのレイを作る（始点は近い面の点、向きは遠い面の点へ）。
        /// @param screenPoint 画面の点（画素。左上が原点、y は下向き。画素の中心にするなら、呼ぶ側で 0.5 を足す）
        /// @param screenSize  画面の大きさ（画素。ビューポートの大きさ）
        /// @param view        ビューの行列（CameraComponent::BuildView の m_view）
        /// @param projection  射影の行列（同じ m_projection。左手系で深度 0〜1）
        /// @return 画面の大きさが 0 以下、値が有限でない、view か projection の逆行列が無いときは std::nullopt
        /// @note  射影の逆とビューの逆を別々に掛ける（まとめた逆行列では、遠い面の点の桁が落ちる。ShadowCascadeFitting と同じ）。
        [[nodiscard]] static std::optional<Ray> TryFromScreenPoint(const Vector2& screenPoint, const Vector2& screenSize, const Matrix& view, const Matrix& projection);

        [[nodiscard]] const Vector3& GetOrigin() const { return m_origin; }

        /// @brief 向き（長さ 1。IsValid が false なら 0 のベクトル）。
        [[nodiscard]] const Vector3& GetDirection() const { return m_direction; }

        /// @brief 始点から distance だけ進んだ点。
        [[nodiscard]] Vector3 GetPoint(float distance) const { return m_origin + m_direction * distance; }

        /// @brief レイと平面（点 planePoint を通り、法線 planeNormal）の交わりの距離。
        /// @param planePoint  平面の上の点
        /// @param planeNormal 平面の法線（長さ 1 でなくてよい。長さが Math::kEpsilon 以下なら std::nullopt）
        /// @return 始点から交わりまでの距離（0 以上）。平行（|d · n| が |n| の Math::kEpsilon 倍以下）、交わりが始点より後ろ、IsValid でない、
        ///         値が有限でないときは std::nullopt（アサートしない）
        [[nodiscard]] std::optional<float> TryIntersectPlane(const Vector3& planePoint, const Vector3& planeNormal) const;

        /// @brief 直線（点 linePoint を通り、向き lineDirection）の上で、レイに最も近い点の位置。
        /// @param linePoint     直線の上の点
        /// @param lineDirection 直線の向き（長さ 1 でなくてよい。長さが Math::kEpsilon 以下なら std::nullopt）
        /// @return linePoint から、lineDirection を長さ 1 にした向きへの符号付きの距離（直線の向きと逆の側は負）。レイと直線がほぼ平行
        ///         （|d × u|² が Math::kEpsilon 以下）、レイの上の最も近い点が始点より後ろ、IsValid でない、値が有限でないときは std::nullopt（アサートしない）
        [[nodiscard]] std::optional<float> TryGetClosestLineParameter(const Vector3& linePoint, const Vector3& lineDirection) const;

        /// @brief 始点が有限で、向きが 0 のベクトルでないか（作るときに長さ 1 にしてあるので、長さを 1 と比べない。丸めで 1 にならないため）。
        [[nodiscard]] bool IsValid() const;

    private:
        Vector3 m_origin;
        Vector3 m_direction = Vector3::Forward();
    };
} // namespace Engine
