#pragma once

#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 回転を、reference に最も近いオイラー角（ラジアン。pitch、yaw、roll。Quaternion::FromEuler と同じ順）にする。
    /// @param rotation  回転（長さ 1 でなくてよい。正規化してから使う）
    /// @param reference 近づける先（前に出していた角）
    /// @return FromEuler に戻すと rotation と同じ回転（符号の違う四元数を含む）になる角のうち、reference との各成分の差の和が最も小さい物。
    ///         reference に有限でない成分があるか、成分の絶対値が 100 周（200π）を越えるときは、正規化した rotation の Quaternion::ToEuler と同じ値
    /// @note  候補は ToEuler の解 (p, y, r) と、もう 1 つの解 (π − p, y + π, r + π) の 2 つ。各成分に 2π の倍数を足して reference に寄せる
    ///        （±π を越えて続く。回り続ける物は値が増え続ける。100 周を越えたら ToEuler の値に戻り、float の桁が粗くなる前に小さくする）。
    ///        ジンバルロック（ToEuler が roll を 0 にする所）では、reference の roll を保ち、yaw を合わせる。
    ///        インスペクターの回転の欄（SceneDebugPanel）が、回転が変わったときに、出していた度から飛ばない値を選ぶのに使う。
    [[nodiscard]] Vector3 ToEulerNearest(const Quaternion& rotation, const Vector3& reference);
} // namespace Engine
