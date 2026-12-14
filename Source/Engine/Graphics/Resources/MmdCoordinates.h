#pragma once

#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    // MMD のファイル（PMX と VMD）の座標の変換（位置、法線、回転、IK の角度の制限、剛体とジョイントの向きと長さ）は、このヘッダの関数だけで行う
    // （PmxParser.cpp と VmdParser.cpp だけが include する）。
    // MMD は左手系で Y が上、モデルは -Z を向き、1 単位は 8 cm。このフレームワークは左手系で Y が上、前は +Z（Transform::Forward()）、1 は 1 m。
    // (-x, y, -z) は Y の周りの 180 度の回転なので、鏡にならず、三角形の順（時計回りが表）と UV はそのまま使える。

    /// @brief MMD の 1 単位の長さ（m）。1 単位は 8 cm とする（mmd_tools の読み込みの既定と同じ。身長 20 単位ほどのモデルが 1.6 m ほどになる）。
    inline constexpr float kMmdMetersPerUnit = 0.08f;

    /// @brief MMD の位置を、このフレームワークの座標にする（Y の周りに 180 度回し、0.08 倍する）。
    /// @note  式の形と掛ける順を変えない（PMX の頂点と骨の位置をビットまで同じに保つため）。
    [[nodiscard]] constexpr Vector3 ConvertMmdPosition(const Vector3& value) {
        return { -value.x * kMmdMetersPerUnit, value.y * kMmdMetersPerUnit, -value.z * kMmdMetersPerUnit };
    }

    /// @brief MMD の法線を、このフレームワークの座標にする（Y の周りに 180 度回す。長さは変えない）。
    [[nodiscard]] constexpr Vector3 ConvertMmdNormal(const Vector3& value) { return { -value.x, value.y, -value.z }; }

    /// @brief MMD の回転（四元数）を、このフレームワークの座標にする（Y の周りに 180 度回すので、軸の x と z の符号だけを変える。回る向きの符号は変わらない）。
    [[nodiscard]] constexpr Quaternion ConvertMmdRotation(const Quaternion& value) { return { -value.x, value.y, -value.z, value.w }; }

    // IK の角度の制限（X、Y、Z の周りの角度。ラジアン）も、Y の周りの 180 度で直す。X と Z の周りの角度は符号が変わるので、
    // その 2 軸は下限と上限が入れ替わる（[下限, 上限] → [-上限, -下限]）。Y の周りの角度はそのまま。

    /// @brief MMD の IK の角度の制限の下限を、このフレームワークの軸の下限にする。
    /// @param lower MMD の下限
    /// @param upper MMD の上限
    /// @return (-upper.x, lower.y, -upper.z)
    [[nodiscard]] constexpr Vector3 ConvertMmdAngleLowerLimit(const Vector3& lower, const Vector3& upper) { return { -upper.x, lower.y, -upper.z }; }

    /// @brief MMD の IK の角度の制限の上限を、このフレームワークの軸の上限にする。
    /// @param lower MMD の下限
    /// @param upper MMD の上限
    /// @return (-lower.x, upper.y, -lower.z)
    [[nodiscard]] constexpr Vector3 ConvertMmdAngleUpperLimit(const Vector3& lower, const Vector3& upper) { return { -lower.x, upper.y, -lower.z }; }

    // PMX の剛体とジョイントの向き（枠）は、Y の周りの 180 度を後に掛けて直す（共役にしない）。局所の軸が PMX と同じ物を指したまま、
    // 置く場所だけがこのフレームワークの座標になるので、局所の軸で決まる値（剛体の大きさ、ジョイントの移動と回転の制限、ばね）は、
    // 符号を変えず、長さだけを 0.08 倍すれば使える（共役にすると局所の X と Z が逆を指し、制限の符号を変えて入れ替える直しが要る）。
    // これは座標の変換としての話で、物理の表は PMX の値のまま持ち、ジョイントの回転の制限を物理エンジンへ渡すときの読み方（MMD の Bullet 2.75 の 6DOF と
    // 同じ向きにするため、回転の 3 軸とも下限と上限の符号を変えて入れ替える）は、ModelPhysicsWorld.cpp の ToJoltLimits にある。

    /// @brief Y の周りの 180 度の回転（(-x, y, -z) にする回転。ConvertMmdFrameRotation が後に掛ける）。
    inline constexpr Quaternion kMmdToFrameworkRotation{ 0.0f, 1.0f, 0.0f, 0.0f };

    /// @brief PMX の剛体とジョイントの向き（オイラー角）を、このフレームワークの座標の向きにする。
    /// @param eulerRadians PMX の回転（X、Y、Z の周りのラジアン）。Z → X → Y の順に回す（YXZ。このフレームワークの書き方で RotZ(z) * RotX(x) * RotY(y)。
    ///                     Quaternion::FromEuler と同じ順）
    /// @return PMX の座標の向きの後に、Y の周りの 180 度を掛けた向き（局所の軸を回すと、PMX の座標で回した軸を (-x, y, -z) にした物になる）
    [[nodiscard]] inline Quaternion ConvertMmdFrameRotation(const Vector3& eulerRadians) {
        return Quaternion::FromEuler(eulerRadians.x, eulerRadians.y, eulerRadians.z) * kMmdToFrameworkRotation;
    }

    /// @brief PMX の剛体とジョイントの局所の軸の長さ（剛体の大きさ、ジョイントの移動の制限）を、m にする（0.08 倍だけ。符号は変えない）。
    /// @note  ConvertMmdFrameRotation の局所の軸は PMX と同じ物を指すので、軸の向きは直さない。
    [[nodiscard]] constexpr Vector3 ConvertMmdFrameLength(const Vector3& value) {
        return { value.x * kMmdMetersPerUnit, value.y * kMmdMetersPerUnit, value.z * kMmdMetersPerUnit };
    }
} // namespace Engine
