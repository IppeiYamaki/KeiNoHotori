#include "Engine/Scene/Components/FogVolumeComponent.h"

#include <cmath>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Scene/Reflection/ComponentRegistration.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/Matrix.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Render/DebugDraw.h"
#include "Engine/Utility/Math/Vector4.h"
#endif

namespace Engine {
    namespace {
        constexpr float kSizeDragSpeed = 0.1f;      ///< 大きさの欄のドラッグの速さ
        constexpr float kDensityDragSpeed = 0.001f; ///< 濃さの欄のドラッグの速さ
        constexpr float kDensityDragMax = 0.5f;     ///< 濃さの欄のドラッグの上限
        constexpr float kFalloffDragMax = 2.0f;     ///< 上への落ち方の欄のドラッグの上限
        constexpr float kMaxHeightFalloff = 10.0f;  ///< 上への落ち方の上限
#if ENGINE_DEBUG_TOOLS
        constexpr Vector4 kBoxColor(0.8f, 0.85f, 0.9f, 1.0f); ///< 箱の線の色（薄い灰色）
#endif
    } // namespace

    FogVolumeComponent::FogVolumeComponent() = default;

    FogVolumeComponent::~FogVolumeComponent() = default;

    void FogVolumeComponent::Describe(TypeBuilder<FogVolumeComponent>& t) {
        ENGINE_PROPERTY(t, "size", GetSize, SetSize).Label("大きさ", "Size").MinExclusive(0.0).Speed(kSizeDragSpeed);
        ENGINE_PROPERTY(t, "density", GetDensity, SetDensity).Label("濃さ", "Density").Range(0.0, 1.0).DragRange(0.0, kDensityDragMax).Speed(kDensityDragSpeed);
        ENGINE_PROPERTY(t, "edgeSoftness", GetEdgeSoftness, SetEdgeSoftness).Label("縁のやわらかさ", "Edge softness").Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "heightFalloff", GetHeightFalloff, SetHeightFalloff)
            .Label("上への落ち方", "Height falloff")
            .Range(0.0, kMaxHeightFalloff)
            .DragRange(0.0, kFalloffDragMax);
    }

    void FogVolumeComponent::SetSize(const Vector3& size) {
        const bool isValid = IsFinite(size) && size.x > 0.0f && size.y > 0.0f && size.z > 0.0f;
        ENGINE_ASSERT(isValid, "Fog volume size must be above 0 on every axis.");
        if (isValid) {
            m_size = size;
        }
    }

    void FogVolumeComponent::SetDensity(float density) {
        const bool isValid = std::isfinite(density) && density >= 0.0f && density <= 1.0f;
        ENGINE_ASSERT(isValid, "Fog volume density must be 0 to 1.");
        if (isValid) {
            m_density = density;
        }
    }

    void FogVolumeComponent::SetEdgeSoftness(float softness) {
        const bool isValid = std::isfinite(softness) && softness >= 0.0f && softness <= 1.0f;
        ENGINE_ASSERT(isValid, "Fog volume edge softness must be 0 to 1.");
        if (isValid) {
            m_edgeSoftness = softness;
        }
    }

    void FogVolumeComponent::SetHeightFalloff(float falloff) {
        const bool isValid = std::isfinite(falloff) && falloff >= 0.0f && falloff <= kMaxHeightFalloff;
        ENGINE_ASSERT(isValid, "Fog volume height falloff must be 0 to 10.");
        if (isValid) {
            m_heightFalloff = falloff;
        }
    }

    bool FogVolumeComponent::BuildFogVolumeData(FogVolumeData& out) const {
        // 1 辺 1 の立方体を、ローカルの大きさに伸ばしてからワールド行列で置く（行ベクトルに右から掛ける）。その逆で、ワールドの点を箱の単位の立方体へ移す
        const Matrix boxToWorld = Matrix::Scaling(m_size) * GetTransform().GetWorldMatrix();
        bool isInvertible = false;
        const Matrix worldToBox = boxToWorld.Inverse(&isInvertible);
        if (!isInvertible) {
            return false;
        }
        out.m_worldToUnitBox = worldToBox;
        out.m_center = boxToWorld.TransformPoint(Vector3(0.0f, 0.0f, 0.0f));
        out.m_density = m_density;
        out.m_edgeSoftness = m_edgeSoftness;
        out.m_heightFalloff = m_heightFalloff;
        out.m_bottomHeight = boxToWorld.TransformPoint(Vector3(0.0f, -0.5f, 0.0f)).y;
        return true;
    }

#if ENGINE_DEBUG_TOOLS
    void FogVolumeComponent::OnDebugDraw(DebugDraw& draw) const { draw.Box(Matrix::Scaling(m_size) * GetTransform().GetWorldMatrix(), kBoxColor); }
#endif

    ENGINE_REGISTER_COMPONENT(FogVolumeComponent, "Rendering");
} // namespace Engine
