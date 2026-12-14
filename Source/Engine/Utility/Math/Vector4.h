#pragma once

#include "Hub/Engine/Math/Vector4.h"

namespace Engine {
    /// @brief 4 次元のベクトル（同次座標、色）。中身は Hub のモジュール engine-math（External/Hub/Engine/Math）。Engine のコードと Game のコードは Engine の名前で使う。
    using Vector4 = hub::Vector4;
    using hub::Lerp;
} // namespace Engine
