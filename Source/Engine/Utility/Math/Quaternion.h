#pragma once

#include "Hub/Engine/Math/Quaternion.h"

namespace Engine {
    /// @brief 回転を表すクォータニオン。中身は Hub のモジュール engine-math（External/Hub/Engine/Math）。Engine のコードと Game のコードは Engine の名前で使う。
    using Quaternion = hub::Quaternion;
    using hub::Slerp;
} // namespace Engine
