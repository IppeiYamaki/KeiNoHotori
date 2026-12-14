#include "Engine/Scene/Components/CameraComponent.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/Matrix.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace {
    /// @brief インスペクターの画角の範囲と速さ（度）。0 に近いと投影の計算がアサートで止まり、180 度以上では投影が壊れる。
    constexpr float kMinFieldOfViewDegrees = 1.0f;
    constexpr float kMaxFieldOfViewDegrees = 179.0f;
    constexpr float kFieldOfViewDragSpeedDegrees = 0.5f;

    /// @brief インスペクターの近い面と遠い面の速さと範囲（近い面は 0 より大きく、遠い面は近い面より kMinClipPlaneGap 以上遠くに保つ。SetClipPlanes のアサート）。
    constexpr float kClipPlaneDragSpeed = 0.01f;
    constexpr float kMinNearZ = 0.001f;
    constexpr float kMaxFarZ = 100000.0f;
    constexpr float kMinClipPlaneGap = 0.001f;
    constexpr float kMaxNearZ = kMaxFarZ - 1.0f; ///< 近い面の欄の上（近い面より遠い遠い面が、遠い面の欄の範囲に入るように）

    /// @brief 近い面 nearZ に合う遠い面（今の遠い面 farZ か、近い面より kMinClipPlaneGap 遠い所）。大きな値で差が float に丸められて消えても、nearZ より大きくする。
    [[nodiscard]] float GetFarZForNearZ(float farZ, float nearZ) {
        return std::max(farZ, std::max(nearZ + kMinClipPlaneGap, std::nextafter(nearZ, std::numeric_limits<float>::max())));
    }

    /// @brief 遠い面 farZ に合う近い面（今の近い面 nearZ か、遠い面より kMinClipPlaneGap 近い所）。大きな値で差が float に丸められて消えても、farZ より小さくする。
    [[nodiscard]] float GetNearZForFarZ(float nearZ, float farZ) {
        return std::min(nearZ, std::min(farZ - kMinClipPlaneGap, std::nextafter(farZ, 0.0f)));
    }

    /// @brief インスペクターのブルームの閾値と強さの速さと上限。
    constexpr float kBloomDragSpeed = 0.01f;
    constexpr float kMaxDebugBloomValue = 10.0f;

    /// @brief インスペクターの露出と肩の始まりの速さと上限（肩の始まりの範囲は、セッターのアサートに当たらない 0〜1）。
    constexpr float kToneMappingDragSpeed = 0.01f;
    constexpr float kMaxDebugExposure = 16.0f; ///< インスペクターの露出の上限（9e1。写実の屋外の明るさを、暗い方へも明るい方へも合わせられる幅）
    constexpr float kMaxToneMappingShoulderStart = 1.0f;

    /// @brief インスペクターの膝、彩度、粒、ガンマの速さと範囲（ガンマの下限は、セッターのアサートに当たらない 0 より大きい所）。
    constexpr float kMaxBloomSoftKnee = 1.0f;
    constexpr float kMaxDebugSaturation = 2.0f;
    constexpr float kFilmGrainDragSpeed = 0.001f;
    constexpr float kMaxDebugFilmGrain = 0.2f;
    constexpr float kMinDebugOutputGamma = 0.1f;
    constexpr float kMaxDebugOutputGamma = 4.0f;

    /// @brief インスペクターの遮蔽（AO）の半径の速さと範囲（下限は、セッターのアサートに当たらない 0 より大きい所）と、強さの上限（0〜1）。
    constexpr float kAmbientOcclusionRadiusDragSpeed = 0.01f;
    constexpr float kMinDebugAmbientOcclusionRadius = 0.01f;
    constexpr float kMaxDebugAmbientOcclusionRadius = 10.0f;
    constexpr float kMaxAmbientOcclusionStrength = 1.0f;

    /// @brief インスペクターの自動の露出の倍率と速さの速さと範囲（9e5c。受け付ける範囲はセッターと同じ）。
    constexpr float kAutoExposureDragSpeed = 0.01f;
    constexpr float kMinDebugAutoExposureMinScale = 0.01f;
    constexpr float kMaxDebugAutoExposureMaxScale = 64.0f;
    constexpr float kMaxDebugAutoExposureSpeed = 10.0f;

    /// @brief インスペクターの夜の青みの明るさの速さと範囲（9e5c）。
    constexpr float kNightTintLuminanceDragSpeed = 0.0005f;
    constexpr float kMinDebugNightTintLuminance = 0.0001f;
    constexpr float kMaxDebugNightTintLuminance = 1.0f;
} // namespace

namespace Engine {
    CameraComponent::CameraComponent() = default;

    CameraComponent::~CameraComponent() = default;

    void CameraComponent::SetClipPlanes(float nearZ, float farZ) {
        ENGINE_ASSERT(nearZ > 0.0f && nearZ < farZ, "Clip planes must satisfy 0 < nearZ < farZ.");
        m_nearZ = nearZ;
        m_farZ = farZ;
    }

    void CameraComponent::SetBloomThreshold(float threshold) {
        const bool isUsable = std::isfinite(threshold) && threshold >= 0.0f;
        ENGINE_ASSERT(isUsable, "A bloom threshold must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        m_bloomThreshold = threshold;
    }

    void CameraComponent::SetBloomIntensity(float intensity) {
        const bool isUsable = std::isfinite(intensity) && intensity >= 0.0f;
        ENGINE_ASSERT(isUsable, "A bloom intensity must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        m_bloomIntensity = intensity;
    }

    void CameraComponent::SetBloomSoftKnee(float softKnee) {
        const bool isUsable = std::isfinite(softKnee) && softKnee >= 0.0f && softKnee <= 1.0f;
        ENGINE_ASSERT(isUsable, "A bloom soft knee must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_bloomSoftKnee = softKnee;
    }

    void CameraComponent::SetToneMappingMode(ToneMappingMode mode) {
        const bool isUsable = mode == ToneMappingMode::None || mode == ToneMappingMode::Shoulder || mode == ToneMappingMode::Filmic;
        ENGINE_ASSERT(isUsable, "A tone mapping mode must be one of ToneMappingMode.");
        if (!isUsable) {
            return;
        }
        m_toneMappingMode = mode;
    }

    void CameraComponent::SetExposure(float exposure) {
        const bool isUsable = std::isfinite(exposure) && exposure >= 0.0f;
        ENGINE_ASSERT(isUsable, "An exposure must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        m_exposure = exposure;
    }

    void CameraComponent::SetToneMappingShoulderStart(float shoulderStart) {
        const bool isUsable = std::isfinite(shoulderStart) && shoulderStart >= 0.0f && shoulderStart <= 1.0f;
        ENGINE_ASSERT(isUsable, "A tone mapping shoulder start must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_toneMappingShoulderStart = shoulderStart;
    }

    void CameraComponent::SetSaturation(float saturation) {
        const bool isUsable = std::isfinite(saturation) && saturation >= 0.0f;
        ENGINE_ASSERT(isUsable, "A saturation must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        m_saturation = saturation;
    }

    void CameraComponent::SetFilmGrain(float filmGrain) {
        const bool isUsable = std::isfinite(filmGrain) && filmGrain >= 0.0f;
        ENGINE_ASSERT(isUsable, "A film grain must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        m_filmGrain = filmGrain;
    }

    void CameraComponent::SetOutputGamma(float gamma) {
        const bool isUsable = std::isfinite(gamma) && gamma > 0.0f;
        ENGINE_ASSERT(isUsable, "An output gamma must be finite and positive.");
        if (!isUsable) {
            return;
        }
        m_outputGamma = gamma;
    }

    void CameraComponent::SetAmbientOcclusionRadius(float radius) {
        const bool isUsable = std::isfinite(radius) && radius > 0.0f;
        ENGINE_ASSERT(isUsable, "An ambient occlusion radius must be finite and positive.");
        if (!isUsable) {
            return;
        }
        m_ambientOcclusionRadius = radius;
    }

    void CameraComponent::SetAmbientOcclusionStrength(float strength) {
        const bool isUsable = std::isfinite(strength) && strength >= 0.0f && strength <= 1.0f;
        ENGINE_ASSERT(isUsable, "An ambient occlusion strength must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_ambientOcclusionStrength = strength;
    }

    void CameraComponent::SetAmbientOcclusionRayCount(std::uint32_t rayCount) {
        const bool isUsable = rayCount >= 1 && rayCount <= PostEffectSettings::kMaxAmbientOcclusionRayCount;
        ENGINE_ASSERT(isUsable, "An ambient occlusion ray count must be 1 to 16.");
        if (!isUsable) {
            return;
        }
        m_ambientOcclusionRayCount = rayCount;
    }

    void CameraComponent::SetAutoExposureMinScale(float minScale) {
        const bool isUsable = std::isfinite(minScale) && minScale > 0.0f && minScale <= 1.0f;
        ENGINE_ASSERT(isUsable, "An auto exposure minimum scale must be finite, positive and at most 1.");
        if (!isUsable) {
            return;
        }
        m_autoExposureMinScale = minScale;
    }

    void CameraComponent::SetAutoExposureMaxScale(float maxScale) {
        const bool isUsable = std::isfinite(maxScale) && maxScale >= 1.0f;
        ENGINE_ASSERT(isUsable, "An auto exposure maximum scale must be finite and at least 1.");
        if (!isUsable) {
            return;
        }
        m_autoExposureMaxScale = maxScale;
    }

    void CameraComponent::SetAutoExposureSpeedUp(float speed) {
        const bool isUsable = std::isfinite(speed) && speed >= 0.0f;
        ENGINE_ASSERT(isUsable, "An auto exposure speed must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        m_autoExposureSpeedUp = speed;
    }

    void CameraComponent::SetAutoExposureSpeedDown(float speed) {
        const bool isUsable = std::isfinite(speed) && speed >= 0.0f;
        ENGINE_ASSERT(isUsable, "An auto exposure speed must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        m_autoExposureSpeedDown = speed;
    }

    void CameraComponent::SetNightTintStrength(float strength) {
        const bool isUsable = std::isfinite(strength) && strength >= 0.0f && strength <= 1.0f;
        ENGINE_ASSERT(isUsable, "A night tint strength must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_nightTintStrength = strength;
    }

    void CameraComponent::SetNightTintStart(float luminance) {
        const bool isUsable = std::isfinite(luminance) && luminance > 0.0f;
        ENGINE_ASSERT(isUsable, "A night tint start luminance must be finite and positive.");
        if (!isUsable) {
            return;
        }
        m_nightTintStart = luminance;
    }

    void CameraComponent::SetNightTintFull(float luminance) {
        const bool isUsable = std::isfinite(luminance) && luminance > 0.0f;
        ENGINE_ASSERT(isUsable, "A night tint full luminance must be finite and positive.");
        if (!isUsable) {
            return;
        }
        m_nightTintFull = luminance;
    }

    RenderView CameraComponent::BuildView(float aspect) const {
        const Transform& transform = GetTransform();
        const Vector3 eye = transform.GetWorldPosition();
        RenderView view;
        view.m_view = Matrix::LookTo(eye, transform.Forward(), transform.Up());
        view.m_projection = Matrix::Perspective(m_fieldOfView, aspect, m_nearZ, m_farZ);
        view.m_position = eye;
        view.m_clearColor = { m_clearColor.x, m_clearColor.y, m_clearColor.z, m_clearColor.w };
        view.m_postEffects.m_isBloomEnabled = m_isBloomEnabled;
        view.m_postEffects.m_bloomThreshold = m_bloomThreshold;
        view.m_postEffects.m_bloomIntensity = m_bloomIntensity;
        view.m_postEffects.m_bloomSoftKnee = m_bloomSoftKnee;
#if ENGINE_DEBUG_TOOLS
        view.m_postEffects.m_shouldShowBloomOnly = m_shouldShowBloomOnly;
#endif
        view.m_postEffects.m_toneMappingMode = m_toneMappingMode;
        view.m_postEffects.m_exposure = m_exposure;
        view.m_postEffects.m_toneMappingShoulderStart = m_toneMappingShoulderStart;
        view.m_postEffects.m_saturation = m_saturation;
        view.m_postEffects.m_filmGrain = m_filmGrain;
        view.m_postEffects.m_outputGamma = m_outputGamma;
        view.m_postEffects.m_isDitherEnabled = m_isDitherEnabled;
        view.m_postEffects.m_isFxaaEnabled = m_isFxaaEnabled;
        view.m_postEffects.m_isAmbientOcclusionEnabled = m_isAmbientOcclusionEnabled;
        view.m_postEffects.m_ambientOcclusionRadius = m_ambientOcclusionRadius;
        view.m_postEffects.m_ambientOcclusionStrength = m_ambientOcclusionStrength;
        view.m_postEffects.m_ambientOcclusionRayCount = m_ambientOcclusionRayCount;
        view.m_postEffects.m_isAutoExposureEnabled = m_isAutoExposureEnabled;
        view.m_postEffects.m_autoExposureMinScale = m_autoExposureMinScale;
        view.m_postEffects.m_autoExposureMaxScale = m_autoExposureMaxScale;
        view.m_postEffects.m_autoExposureSpeedUp = m_autoExposureSpeedUp;
        view.m_postEffects.m_autoExposureSpeedDown = m_autoExposureSpeedDown;
        view.m_postEffects.m_nightTintStrength = m_nightTintStrength;
        view.m_postEffects.m_nightTintColor = m_nightTintColor;
        view.m_postEffects.m_nightTintStart = m_nightTintStart;
        view.m_postEffects.m_nightTintFull = m_nightTintFull;
#if ENGINE_DEBUG_TOOLS
        view.m_postEffects.m_shouldShowAmbientOcclusionOnly = m_shouldShowAmbientOcclusionOnly;
#endif
        return view;
    }

    void CameraComponent::Describe(TypeBuilder<CameraComponent>& t) {
        // 範囲は、セッターのアサートに当たらない所に収める（前のインスペクターの欄と同じ値）
        ENGINE_PROPERTY(t, "fieldOfView", GetFieldOfView, SetFieldOfView).Label("画角", "Field of view").Angle(kFieldOfViewDragSpeedDegrees).DragRangeDegrees(kMinFieldOfViewDegrees, kMaxFieldOfViewDegrees).MinExclusive(0.0).MaxExclusive(std::numbers::pi);
        t.Property("nearZ", &CameraComponent::GetNearZ, [](CameraComponent& c, float nearZ) { c.SetClipPlanes(nearZ, GetFarZForNearZ(c.GetFarZ(), nearZ)); })
            .Label("近い面", "Near plane")
            .Speed(kClipPlaneDragSpeed)
            .DragRange(kMinNearZ, kMaxNearZ).MinExclusive(0.0)
            .Code("SetClipPlanes({nearZ}, {farZ})");
        t.Property("farZ", &CameraComponent::GetFarZ, [](CameraComponent& c, float farZ) { c.SetClipPlanes(GetNearZForFarZ(c.GetNearZ(), farZ), farZ); })
            .Label("遠い面", "Far plane")
            .Speed(kClipPlaneDragSpeed)
            .DragRange(kMinNearZ + kMinClipPlaneGap, kMaxFarZ).MinExclusive(kMinClipPlaneGap)
            .Code("SetClipPlanes({nearZ}, {farZ})");
        ENGINE_PROPERTY(t, "clearColor", GetClearColor, SetClearColor).Label("背景の色", "Clear color").ColorRgb();
        ENGINE_PROPERTY(t, "priority", GetPriority, SetPriority).Label("優先度", "Priority");
        t.BeginGroup("ブルーム", "Bloom");
        ENGINE_PROPERTY(t, "bloom", IsBloomEnabled, SetBloomEnabled).Label("ブルーム", "Bloom");
        ENGINE_PROPERTY(t, "bloomThreshold", GetBloomThreshold, SetBloomThreshold).Label("ブルームの閾値", "Bloom threshold").Speed(kBloomDragSpeed).DragRange(0.0, kMaxDebugBloomValue).Min(0.0);
        ENGINE_PROPERTY(t, "bloomIntensity", GetBloomIntensity, SetBloomIntensity).Label("ブルームの強さ", "Bloom intensity").Speed(kBloomDragSpeed).DragRange(0.0, kMaxDebugBloomValue).Min(0.0);
        ENGINE_PROPERTY(t, "bloomSoftKnee", GetBloomSoftKnee, SetBloomSoftKnee).Label("ブルームのやわらかい膝", "Bloom soft knee").Speed(kBloomDragSpeed).Range(0.0, kMaxBloomSoftKnee);
        t.EndGroup();
        t.BeginGroup("出口の色", "Output color");
        ENGINE_PROPERTY(t, "exposure", GetExposure, SetExposure).Label("露出", "Exposure").Speed(kToneMappingDragSpeed).DragRange(0.0, kMaxDebugExposure).Min(0.0);
        ENGINE_PROPERTY(t, "toneMapping", GetToneMappingMode, SetToneMappingMode)
            .Label("出口の曲線", "Tone mapping")
            .Enum({ EnumItem(ToneMappingMode::None, "None", "None", "None"), EnumItem(ToneMappingMode::Shoulder, "Shoulder", "Shoulder", "Shoulder"),
                EnumItem(ToneMappingMode::Filmic, "Filmic", "Filmic", "Filmic") });
        ENGINE_PROPERTY(t, "toneMappingShoulderStart", GetToneMappingShoulderStart, SetToneMappingShoulderStart)
            .Label("トーンマップの肩の始まり", "Tone mapping shoulder start")
            .Speed(kToneMappingDragSpeed)
            .Range(0.0, kMaxToneMappingShoulderStart);
        ENGINE_PROPERTY(t, "saturation", GetSaturation, SetSaturation).Label("彩度", "Saturation").Speed(kToneMappingDragSpeed).DragRange(0.0, kMaxDebugSaturation).Min(0.0);
        ENGINE_PROPERTY(t, "filmGrain", GetFilmGrain, SetFilmGrain).Label("粒", "Film grain").Speed(kFilmGrainDragSpeed).DragRange(0.0, kMaxDebugFilmGrain).Min(0.0);
        ENGINE_PROPERTY(t, "outputGamma", GetOutputGamma, SetOutputGamma).Label("出口のガンマ", "Output gamma").Speed(kToneMappingDragSpeed).DragRange(kMinDebugOutputGamma, kMaxDebugOutputGamma).MinExclusive(0.0);
        ENGINE_PROPERTY(t, "dither", IsDitherEnabled, SetDitherEnabled).Label("ディザ", "Dither");
        ENGINE_PROPERTY(t, "fxaa", IsFxaaEnabled, SetFxaaEnabled).Label("アンチエイリアス（FXAA）", "FXAA");
        t.EndGroup();
        t.BeginGroup("遮蔽（AO）", "Ambient occlusion");
        ENGINE_PROPERTY(t, "ambientOcclusion", IsAmbientOcclusionEnabled, SetAmbientOcclusionEnabled).Label("遮蔽（AO）", "Ambient occlusion");
        ENGINE_PROPERTY(t, "ambientOcclusionRadius", GetAmbientOcclusionRadius, SetAmbientOcclusionRadius)
            .Label("AO の半径", "AO radius")
            .Speed(kAmbientOcclusionRadiusDragSpeed)
            .DragRange(kMinDebugAmbientOcclusionRadius, kMaxDebugAmbientOcclusionRadius).MinExclusive(0.0);
        ENGINE_PROPERTY(t, "ambientOcclusionStrength", GetAmbientOcclusionStrength, SetAmbientOcclusionStrength)
            .Label("AO の強さ", "AO strength")
            .Speed(kToneMappingDragSpeed)
            .Range(0.0, kMaxAmbientOcclusionStrength);
        // 光線の数は 1〜kMaxAmbientOcclusionRayCount の数を選ぶ欄
        std::vector<FieldEnumItem> rayCounts;
        for (std::uint32_t count = 1; count <= PostEffectSettings::kMaxAmbientOcclusionRayCount; ++count) {
            const std::string text = std::to_string(count);
            rayCounts.push_back(EnumItem(count, text, text, text));
        }
        ENGINE_PROPERTY(t, "ambientOcclusionRayCount", GetAmbientOcclusionRayCount, SetAmbientOcclusionRayCount).Label("AO の光線の数", "AO ray count").Enum(std::move(rayCounts));
        t.EndGroup();
        t.BeginGroup("自動の露出", "Auto exposure");
        ENGINE_PROPERTY(t, "autoExposure", IsAutoExposureEnabled, SetAutoExposureEnabled).Label("自動の露出", "Auto exposure");
        ENGINE_PROPERTY(t, "autoExposureMinScale", GetAutoExposureMinScale, SetAutoExposureMinScale)
            .Label("倍率の下限", "Minimum scale")
            .Speed(kAutoExposureDragSpeed)
            .DragRange(kMinDebugAutoExposureMinScale, 1.0)
            .MinExclusive(0.0)
            .Max(1.0);
        ENGINE_PROPERTY(t, "autoExposureMaxScale", GetAutoExposureMaxScale, SetAutoExposureMaxScale).Label("倍率の上限", "Maximum scale").Speed(kAutoExposureDragSpeed).DragRange(1.0, kMaxDebugAutoExposureMaxScale).Min(1.0);
        ENGINE_PROPERTY(t, "autoExposureSpeedUp", GetAutoExposureSpeedUp, SetAutoExposureSpeedUp).Label("明るくなる速さ", "Speed up").Speed(kAutoExposureDragSpeed).DragRange(0.0, kMaxDebugAutoExposureSpeed).Min(0.0);
        ENGINE_PROPERTY(t, "autoExposureSpeedDown", GetAutoExposureSpeedDown, SetAutoExposureSpeedDown).Label("暗くなる速さ", "Speed down").Speed(kAutoExposureDragSpeed).DragRange(0.0, kMaxDebugAutoExposureSpeed).Min(0.0);
        t.EndGroup();
        t.BeginGroup("夜の青み", "Night tint");
        ENGINE_PROPERTY(t, "nightTintStrength", GetNightTintStrength, SetNightTintStrength).Label("夜の青みの強さ", "Night tint strength").Speed(kToneMappingDragSpeed).Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "nightTintColor", GetNightTintColor, SetNightTintColor).Label("青みの色", "Night tint color").Color();
        ENGINE_PROPERTY(t, "nightTintStart", GetNightTintStart, SetNightTintStart)
            .Label("始まる明るさ", "Start luminance")
            .Speed(kNightTintLuminanceDragSpeed)
            .DragRange(kMinDebugNightTintLuminance, kMaxDebugNightTintLuminance)
            .MinExclusive(0.0);
        ENGINE_PROPERTY(t, "nightTintFull", GetNightTintFull, SetNightTintFull)
            .Label("全部青みになる明るさ", "Full luminance")
            .Speed(kNightTintLuminanceDragSpeed)
            .DragRange(kMinDebugNightTintLuminance, kMaxDebugNightTintLuminance)
            .MinExclusive(0.0);
        t.EndGroup();
    }

#if ENGINE_DEBUG_TOOLS
    void CameraComponent::OnDebugGui(IDebugGui& gui) {
        // 値の欄は欄の表（Describe）が出す。ここは確かめ用の切り替えだけ（セッターは無く、保存もコピーもしない）
        const DebugLanguage language = gui.GetLanguage();
        bool shouldShowBloomOnly = m_shouldShowBloomOnly;
        if (gui.Edit(SelectDebugText(language, "ブルームだけを見る###Show bloom only", "Show bloom only"), shouldShowBloomOnly)) {
            m_shouldShowBloomOnly = shouldShowBloomOnly;
        }
        bool shouldShowAmbientOcclusionOnly = m_shouldShowAmbientOcclusionOnly;
        if (gui.Edit(SelectDebugText(language, "AO だけを見る###Show AO only", "Show AO only"), shouldShowAmbientOcclusionOnly)) {
            m_shouldShowAmbientOcclusionOnly = shouldShowAmbientOcclusionOnly;
        }
    }
#endif

    ENGINE_REGISTER_COMPONENT(CameraComponent, "Rendering");
} // namespace Engine
