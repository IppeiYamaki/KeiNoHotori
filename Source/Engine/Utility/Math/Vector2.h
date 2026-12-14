#pragma once

#include "Hub/Engine/Math/Vector2.h"

namespace Engine {
    /// @brief 2 次元のベクトル。中身は Hub のモジュール engine-math（External/Hub/Engine/Math）。Engine のコードと Game のコードは Engine の名前で使う。
    using Vector2 = hub::Vector2;
    using hub::Lerp;
} // namespace Engine
