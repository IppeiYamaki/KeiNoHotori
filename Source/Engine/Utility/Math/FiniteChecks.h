#pragma once

#include <cmath>

#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief 成分が全部有限か（NaN と ±inf が無いか）。セッターのアサートと、値を受けるかの確かめに使う。
    /// @note  FW のコード（Hub の engine-math には入れていない。HUB-MOD-006）。使う .cpp でだけ include する
    ///        （ImGui の欄の float の配列を見る版を、自分の .cpp に持つファイルがあるため）。
    [[nodiscard]] inline bool IsFinite(const Vector2& value) { return std::isfinite(value.x) && std::isfinite(value.y); }

    /// @brief 成分が全部有限か（NaN と ±inf が無いか）。
    [[nodiscard]] inline bool IsFinite(const Vector3& value) { return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z); }

    /// @brief 成分が全部有限か（NaN と ±inf が無いか）。
    [[nodiscard]] inline bool IsFinite(const Vector4& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
    }

    /// @brief 成分が全部有限か（NaN と ±inf が無いか）。
    [[nodiscard]] inline bool IsFinite(const Quaternion& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
    }
} // namespace Engine
