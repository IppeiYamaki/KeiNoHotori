#pragma once

#include "Hub/Engine/Math/Vector3.h"

namespace Engine {
    /// @brief 3 次元のベクトル（左手系・Y が上・Z が前）。中身は Hub のモジュール engine-math（External/Hub/Engine/Math）。Engine のコードと Game のコードは Engine の名前で使う。
    using Vector3 = hub::Vector3;
    using hub::Lerp;
} // namespace Engine
