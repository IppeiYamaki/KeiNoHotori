#include "Engine/Scene/Components/WetnessVolume.h"

#include <cmath>

#include "Engine/Scene/Reflection/ComponentRegistration.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Scene/WetnessSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/Matrix.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Render/DebugDraw.h"
#include "Engine/Utility/Math/Vector4.h"
#endif

namespace Engine {
    namespace {
        constexpr float kSizeDragSpeed = 0.05f; ///< 大きさの欄のドラッグの速さ
        constexpr float kRateDragSpeed = 0.01f; ///< 濡らす速さの欄のドラッグの速さ
        constexpr float kRateDragMax = 10.0f;   ///< 濡らす速さの欄のドラッグの上限（0.1 秒で濡れきる）
#if ENGINE_DEBUG_TOOLS
        constexpr Vector4 kWetColor(0.3f, 0.75f, 1.0f, 1.0f);    ///< Wet の箱の線の色（水色）
        constexpr Vector4 kShelterColor(0.6f, 0.6f, 0.6f, 1.0f); ///< RainShelter の箱の線の色（灰色）
#endif
    } // namespace

    WetnessVolume::WetnessVolume() = default;

    WetnessVolume::~WetnessVolume() = default;

    void WetnessVolume::Describe(TypeBuilder<WetnessVolume>& t) {
        ENGINE_PROPERTY(t, "mode", GetMode, SetMode)
            .Label("働き", "Mode")
            .Enum({ EnumItem(WetnessVolumeMode::Wet, "Wet", "濡らす", "Wet"), EnumItem(WetnessVolumeMode::RainShelter, "RainShelter", "雨よけ", "Rain shelter") });
        ENGINE_PROPERTY(t, "size", GetSize, SetSize).Label("大きさ", "Size").MinExclusive(0.0).Speed(kSizeDragSpeed);
        const auto isWet = [](const WetnessVolume& volume) { return volume.GetMode() == WetnessVolumeMode::Wet; };
        ENGINE_PROPERTY(t, "wettingRate", GetWettingRate, SetWettingRate).Label("毎秒の濡れ", "Wetting rate").Min(0.0).DragRange(0.0, kRateDragMax).Speed(kRateDragSpeed).VisibleIf(isWet);
    }

    void WetnessVolume::SetSize(const Vector3& size) {
        const bool isValid = IsFinite(size) && size.x > 0.0f && size.y > 0.0f && size.z > 0.0f;
        ENGINE_ASSERT(isValid, "Wetness volume size must be above 0 on every axis.");
        if (isValid) {
            m_size = size;
        }
    }

    void WetnessVolume::SetWettingRate(float ratePerSecond) {
        const bool isValid = std::isfinite(ratePerSecond) && ratePerSecond >= 0.0f;
        ENGINE_ASSERT(isValid, "Wetting rate must be 0 or above.");
        if (isValid) {
            m_wettingRate = ratePerSecond;
        }
    }

    bool WetnessVolume::Contains(const Vector3& worldPoint) const {
        bool isInvertible = false;
        const Matrix toLocal = GetTransform().GetWorldMatrix().Inverse(&isInvertible);
        if (!isInvertible) {
            return false;
        }
        const Vector3 local = toLocal.TransformPoint(worldPoint);
        const Vector3 half = m_size * 0.5f;
        return std::abs(local.x) <= half.x && std::abs(local.y) <= half.y && std::abs(local.z) <= half.z;
    }

#if ENGINE_DEBUG_TOOLS
    void WetnessVolume::OnDebugDraw(DebugDraw& draw) const {
        // 1 辺 1 の立方体を、ローカルの大きさに伸ばしてからワールド行列で置く（行ベクトルに右から掛ける）
        draw.Box(Matrix::Scaling(m_size) * GetTransform().GetWorldMatrix(), m_mode == WetnessVolumeMode::Wet ? kWetColor : kShelterColor);
    }
#endif

    void WetnessVolume::OnStart() { GetScene().GetWetness().RegisterVolume(this); }

    void WetnessVolume::OnEnable() { GetScene().GetWetness().RegisterVolume(this); }

    void WetnessVolume::OnDisable() { GetScene().GetWetness().UnregisterVolume(this); }

    void WetnessVolume::OnDestroy() { GetScene().GetWetness().UnregisterVolume(this); }

    ENGINE_REGISTER_COMPONENT(WetnessVolume, "Rendering");
} // namespace Engine
