#include "Hub/Engine/Math/Vector3.h"

#include <cmath>

#include "Hub/Engine/Math/MathConstants.h"

namespace hub {
    float Vector3::Length() const noexcept { return std::sqrt(LengthSquared()); }

    Vector3 Vector3::Normalized() const noexcept {
        const float length = Length();
        if (length < math::kEpsilon) {
            return Zero();
        }
        return *this / length;
    }
} // namespace hub
