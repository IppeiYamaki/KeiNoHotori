#pragma once

#include "Hub/Engine/Math/Matrix.h"

namespace Engine {
    /// @brief 4x4 の行列（行優先、行ベクトルに右から掛ける）。中身は Hub のモジュール engine-math（External/Hub/Engine/Math）。Engine のコードと Game のコードは Engine の名前で使う。
    using Matrix = hub::Matrix;
} // namespace Engine
