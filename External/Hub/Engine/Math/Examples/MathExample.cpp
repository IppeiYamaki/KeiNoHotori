// engine-math の使い方の例。座標系の約束（左手系・Y が上・行ベクトル）を確かめながら、主な API を使う。
// 確かめ方（HUB-MOD-005）: Math.vcxitems を共有プロジェクトとして参照したコンソールのプロジェクトに、このファイルを一時的に足して
// ビルドし、実行する。すべて通れば「ALL PASSED」と表示し、終了コード 0 を返す。

#include <cmath>
#include <cstdio>

#include "Hub/Engine/Math/MathConstants.h"
#include "Hub/Engine/Math/Matrix.h"
#include "Hub/Engine/Math/Quaternion.h"
#include "Hub/Engine/Math/Vector3.h"

namespace {
    /// @brief 2 つのベクトルが、誤差の範囲で等しいか。
    [[nodiscard]] bool IsNear(const hub::Vector3& a, const hub::Vector3& b) {
        const float tolerance = 1.0e-4f;
        return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance && std::abs(a.z - b.z) <= tolerance;
    }
} // namespace

int main() {
    int failureCount = 0;
    const auto check = [&failureCount](bool isPassed, const char* description) {
        std::printf("%s %s\n", isPassed ? "ok  " : "FAIL", description);
        if (!isPassed) {
            ++failureCount;
        }
    };

    // 1. 左手系: Y 軸の周りに +90 度回すと、前（+Z）が右（+X）を向く。角度はラジアン
    const hub::Quaternion yaw90 = hub::Quaternion::FromAxisAngle(hub::Vector3::Up(), hub::math::ToRadians(90.0f));
    check(IsNear(yaw90.Rotate(hub::Vector3::Forward()), hub::Vector3::Right()), "yaw +90 turns Forward into Right (left-handed)");
    check(IsNear(hub::Vector3::Right().Cross(hub::Vector3::Up()), hub::Vector3::Forward()), "Right x Up = Forward");

    // 2. 行ベクトル: A * B は「A の後に B」
    const hub::Matrix scale = hub::Matrix::Scaling(hub::Vector3(2.0f, 2.0f, 2.0f));
    const hub::Matrix translation = hub::Matrix::Translation(hub::Vector3(10.0f, 0.0f, 0.0f));
    check(IsNear((scale * translation).TransformPoint(hub::Vector3(1.0f, 0.0f, 0.0f)), hub::Vector3(12.0f, 0.0f, 0.0f)), "scale * translation = scale, then translate");

    // 3. Transform の行列: 拡大縮小 → 回転 → 平行移動
    const hub::Matrix world = hub::Matrix::FromTranslationRotationScale(hub::Vector3(0.0f, 1.0f, 0.0f), yaw90, hub::Vector3::One());
    check(IsNear(world.TransformPoint(hub::Vector3::Forward()), hub::Vector3(1.0f, 1.0f, 0.0f)), "FromTranslationRotationScale");

    // 4. 逆行列（逆行列がないときは単位行列が返るので、outIsInvertible で確かめる）
    bool isInvertible = false;
    const hub::Matrix inverse = world.Inverse(&isInvertible);
    check(isInvertible && IsNear((world * inverse).TransformPoint(hub::Vector3(3.0f, 4.0f, 5.0f)), hub::Vector3(3.0f, 4.0f, 5.0f)), "Inverse");

    // 5. 前（+Z）を指定した向きに向ける回転
    const hub::Vector3 direction(1.0f, 0.0f, 1.0f);
    check(IsNear(hub::Quaternion::LookRotation(direction, hub::Vector3::Up()).Rotate(hub::Vector3::Forward()), direction.Normalized()), "LookRotation");

    // 6. 回転の合成も「この回転の後に rhs の回転」
    const hub::Quaternion pitch90 = hub::Quaternion::FromAxisAngle(hub::Vector3::Right(), hub::math::ToRadians(90.0f));
    const hub::Vector3 v(0.0f, 0.0f, 1.0f);
    check(IsNear((yaw90 * pitch90).Rotate(v), pitch90.Rotate(yaw90.Rotate(v))), "q1 * q2 = q1, then q2");

    std::printf("%s (%d failures)\n", failureCount == 0 ? "ALL PASSED" : "FAILED", failureCount);
    return failureCount == 0 ? 0 : 1;
}
