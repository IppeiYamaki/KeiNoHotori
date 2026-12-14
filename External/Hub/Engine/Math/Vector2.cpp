#include "Hub/Engine/Math/Vector2.h"

#include <cmath>

#include "Hub/Engine/Math/MathConstants.h"

namespace hub {
    float Vector2::Length() const noexcept { return std::sqrt(LengthSquared()); }

    Vector2 Vector2::Normalized() const noexcept {
        const float length = Length();
        if (length < math::kEpsilon) {
            return Zero();
        }
        return *this / length;
    }
} // namespace hub
