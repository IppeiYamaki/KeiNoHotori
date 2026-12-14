#include "Engine/Scene/Components/LightComponent.h"

#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "Engine/Graphics/Texture.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/ColorSpace.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

#if ENGINE_DEBUG_TOOLS
#include <algorithm>

#include "Engine/Render/DebugDraw.h"
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace {
    /// @brief インスペクターの強さの範囲と速さ。
    constexpr float kMaxIntensity = 100.0f;
    constexpr float kIntensityDragSpeed = 0.01f;

    /// @brief インスペクターの影の距離の範囲と速さ（m）。
    constexpr float kMinDebugShadowDistance = 0.1f;
    constexpr float kMaxDebugShadowDistance = 1000.0f;
    constexpr float kShadowDistanceDragSpeed = 0.1f;

    /// @brief インスペクターの影の強さとずらしの速さと、ずらしの上限（テクセルの大きさの単位）。
    constexpr float kShadowStrengthDragSpeed = 0.01f;
    constexpr float kShadowBiasDragSpeed = 0.01f;
    constexpr float kMaxDebugShadowBias = 10.0f;

    /// @brief インスペクターの範囲の範囲と速さ（m）。
    constexpr float kMinDebugRange = 0.01f;
    constexpr float kMaxDebugRange = 100.0f;
    constexpr float kRangeDragSpeed = 0.01f;

    /// @brief インスペクターのスポットの角度の範囲と速さ（度）。外側は 0 と 180 を含まない（セッターのアサートに当たらない）。
    constexpr float kMinDebugSpotAngleDegrees = 1.0f;
    constexpr float kMaxDebugSpotAngleDegrees = 179.0f;
    constexpr float kSpotAngleDragSpeedDegrees = 0.1f;

#if ENGINE_DEBUG_TOOLS
    /// @brief 届く範囲の線の色（光の色を、最も大きい成分が 1 になるように割る。強さは掛けない。黒か有限でない色は灰色）。
    [[nodiscard]] Engine::Vector4 MakeRangeLineColor(const Engine::Vector3& color) {
        const float largest = std::max({ color.x, color.y, color.z });
        if (!(largest > 0.0f) || !std::isfinite(largest)) {
            return Engine::Vector4(0.5f, 0.5f, 0.5f, 1.0f);
        }
        return Engine::Vector4(std::max(color.x, 0.0f) / largest, std::max(color.y, 0.0f) / largest, std::max(color.z, 0.0f) / largest, 1.0f);
    }
#endif
} // namespace

namespace Engine {
    // 段の数の上限は、ShadowPass のアトラスの枠の数と同じ（LightComponent.h は Render を include しないので、ここで結ぶ）
    static_assert(LightComponent::kMaxShadowCascadeCount == ShadowCascades::kMaxCount, "kMaxShadowCascadeCount must match ShadowCascades::kMaxCount.");

    LightComponent::LightComponent() = default;

    LightComponent::~LightComponent() = default;

    void LightComponent::SetRange(float range) {
        const bool isUsable = std::isfinite(range) && range > 0.0f;
        ENGINE_ASSERT(isUsable, "A light range must be finite and greater than 0.");
        // 使えない値は、Release でも置かない（範囲の窓が 0 で割ることになるため）
        if (!isUsable) {
            return;
        }
        m_range = range;
    }

    void LightComponent::SetSpotAngle(float angle) {
        const bool isUsable = std::isfinite(angle) && angle > 0.0f && angle < Math::kPi;
        ENGINE_ASSERT(isUsable, "A spot angle must be greater than 0 and less than pi.");
        if (!isUsable) {
            return;
        }
        m_spotAngle = angle;
    }

    void LightComponent::SetSpotInnerAngle(float angle) {
        const bool isUsable = std::isfinite(angle) && angle >= 0.0f && angle < Math::kPi;
        ENGINE_ASSERT(isUsable, "A spot inner angle must be 0 or more and less than pi.");
        if (!isUsable) {
            return;
        }
        m_spotInnerAngle = angle;
    }

    void LightComponent::SetShadowDistance(float distance) {
        const bool isUsable = std::isfinite(distance) && distance > 0.0f;
        ENGINE_ASSERT(isUsable, "A shadow distance must be finite and greater than 0.");
        // 使えない値は、Release でも置かない（影の段が作れなくなるため）
        if (!isUsable) {
            return;
        }
        m_shadowDistance = distance;
    }

    void LightComponent::SetVegetationShadowDistance(float distance) {
        const bool isUsable = std::isfinite(distance) && distance >= 0.0f;
        ENGINE_ASSERT(isUsable, "A vegetation shadow distance must be finite and 0 or more.");
        if (!isUsable) {
            return;
        }
        m_vegetationShadowDistance = distance;
    }

    void LightComponent::SetShadowStrength(float strength) {
        const bool isUsable = std::isfinite(strength) && strength >= 0.0f && strength <= 1.0f;
        ENGINE_ASSERT(isUsable, "A shadow strength must be 0 to 1.");
        if (!isUsable) {
            return;
        }
        m_shadowStrength = strength;
    }

    void LightComponent::SetShadowCascadeCount(std::uint32_t count) {
        const bool isUsable = count >= 1 && count <= kMaxShadowCascadeCount;
        ENGINE_ASSERT(isUsable, "A shadow cascade count must be 1 to 4.");
        if (!isUsable) {
            return;
        }
        m_shadowCascadeCount = count;
    }

    void LightComponent::SetShadowDepthBias(float bias) {
        const bool isUsable = std::isfinite(bias) && bias >= 0.0f;
        ENGINE_ASSERT(isUsable, "A shadow depth bias must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        m_shadowDepthBias = bias;
    }

    void LightComponent::SetShadowNormalBias(float bias) {
        const bool isUsable = std::isfinite(bias) && bias >= 0.0f;
        ENGINE_ASSERT(isUsable, "A shadow normal bias must be finite and not negative.");
        if (!isUsable) {
            return;
        }
        m_shadowNormalBias = bias;
    }

    LightData LightComponent::BuildLightData() const {
        // 色はシェーダーの値に直してから、強さ（光の量の倍率）を掛ける（9e1。ToShaderColor）
        const Vector3 color = ToShaderColor(m_color) * m_intensity;
        const Vector3 ambientColor = ToShaderColor(m_ambientColor);
        LightData light;
        light.m_direction = GetTransform().Forward();
        light.m_color = { color.x, color.y, color.z, 1.0f };
        light.m_ambientColor = { ambientColor.x, ambientColor.y, ambientColor.z, 1.0f };
        light.m_shouldCastShadows = m_isShadowCastingEnabled;
        light.m_shadowDistance = m_shadowDistance;
        light.m_vegetationShadowDistance = m_vegetationShadowDistance;
        light.m_shadowStrength = m_shadowStrength;
        light.m_shadowCascadeCount = m_shadowCascadeCount;
        light.m_shadowDepthBias = m_shadowDepthBias;
        light.m_shadowNormalBias = m_shadowNormalBias;
        light.m_shadowTechnique = m_shadowTechnique;
#if ENGINE_DEBUG_TOOLS
        light.m_shouldShowShadowCascades = m_shouldShowShadowCascades;
#endif
        return light;
    }

    PunctualLightData LightComponent::BuildPunctualLightData() const {
        const Transform& transform = GetTransform();
        PunctualLightData light;
        light.m_position = transform.GetWorldPosition();
        light.m_direction = transform.Forward();
        light.m_color = ToShaderColor(m_color) * m_intensity; // 色をシェーダーの値に直してから強さを掛ける（9e1）
        light.m_range = m_range;
        light.m_isDistanceFadeEnabled = m_isDistanceFadeEnabled;
        light.m_castsShadows = m_isPunctualShadowEnabled;
        if (m_type == LightType::Spot && m_cookie != nullptr) {
            light.m_cookieTextureIndex = m_cookie->GetSrvIndex(); // 場面で読む SRV（色の絵は線形の値で読む。COL-001）
        }
        if (m_type == LightType::Spot) {
            // 内側が外側より大きくても、そのまま入れる（シェーダーが cos の幅を下限 1e-4 に収めるので、外側の所で硬い縁になる）
            light.m_spotCosOuter = std::cos(m_spotAngle * 0.5f);
            light.m_spotCosInner = std::cos(m_spotInnerAngle * 0.5f);
        }
        return light;
    }

    void LightComponent::Describe(TypeBuilder<LightComponent>& t) {
        // 種類で出す欄が変わる（範囲は点光源とスポット、2 つの角度はスポット、環境光と影は平行光源だけ）。保存とコードとしてコピーは種類によらず全部
        // （種類を変えた後も、同じ値になるように）。範囲は、セッターのアサートに当たらない所に収める（前のインスペクターの欄と同じ値）
        const auto isDirectional = [](const LightComponent& light) { return light.GetType() == LightType::Directional; };
        const auto isSpot = [](const LightComponent& light) { return light.GetType() == LightType::Spot; };
        ENGINE_PROPERTY(t, "type", GetType, SetType)
            .Label("種類", "Type")
            .Enum({ EnumItem(LightType::Directional, "Directional", "Directional", "Directional"), EnumItem(LightType::Point, "Point", "Point", "Point"),
                EnumItem(LightType::Spot, "Spot", "Spot", "Spot") });
        ENGINE_PROPERTY(t, "color", GetColor, SetColor).Label("色", "Color").Color();
        ENGINE_PROPERTY(t, "intensity", GetIntensity, SetIntensity).Label("強さ", "Intensity").Speed(kIntensityDragSpeed).DragRange(0.0, kMaxIntensity);
        ENGINE_PROPERTY(t, "range", GetRange, SetRange)
            .Label("範囲", "Range")
            .Speed(kRangeDragSpeed)
            .DragRange(kMinDebugRange, kMaxDebugRange).MinExclusive(0.0)
            .VisibleIf([](const LightComponent& light) { return light.GetType() != LightType::Directional; });
        ENGINE_PROPERTY(t, "spotAngle", GetSpotAngle, SetSpotAngle)
            .Label("外側の角度", "Spot angle")
            .Angle(kSpotAngleDragSpeedDegrees).DragRangeDegrees(kMinDebugSpotAngleDegrees, kMaxDebugSpotAngleDegrees).MinExclusive(0.0).MaxExclusive(std::numbers::pi)
            .VisibleIf(isSpot);
        ENGINE_PROPERTY(t, "spotInnerAngle", GetSpotInnerAngle, SetSpotInnerAngle)
            .Label("内側の角度", "Spot inner angle")
            .Angle(kSpotAngleDragSpeedDegrees).DragRangeDegrees(0.0, kMaxDebugSpotAngleDegrees).Min(0.0).MaxExclusive(std::numbers::pi)
            .VisibleIf(isSpot);
        // 遠くの光を薄めて外すか、範囲の線を出すか（点光源とスポット。9e5a）
        ENGINE_PROPERTY(t, "distanceFade", IsDistanceFadeEnabled, SetDistanceFadeEnabled)
            .Label("遠くで薄める", "Distance fade")
            .VisibleIf([](const LightComponent& light) { return light.GetType() != LightType::Directional; });
        ENGINE_PROPERTY(t, "debugLines", IsDebugLinesEnabled, SetDebugLinesEnabled)
            .Label("範囲の線を出す", "Show range lines")
            .VisibleIf([](const LightComponent& light) { return light.GetType() != LightType::Directional; });
        // 点光源とスポットの影（平行光源の shadowCasting とは別の欄。既定 false。9e5b）
        ENGINE_PROPERTY(t, "punctualShadow", IsPunctualShadowEnabled, SetPunctualShadowEnabled)
            .Label("影を落とす", "Cast shadows")
            .VisibleIf([](const LightComponent& light) { return light.GetType() != LightType::Directional; });
        // スポットの光の模様（テクスチャのアセット。既定は無し。9e5b の b④）
        ENGINE_PROPERTY(t, "cookie", GetCookie, SetCookie).Label("模様", "Cookie").VisibleIf(isSpot);
        ENGINE_PROPERTY(t, "ambientColor", GetAmbientColor, SetAmbientColor).Label("環境光の色", "Ambient color").Color().VisibleIf(isDirectional);
        ENGINE_PROPERTY(t, "shadowCasting", IsShadowCastingEnabled, SetShadowCastingEnabled).Label("影を落とす", "Cast shadows").VisibleIf(isDirectional);
        ENGINE_PROPERTY(t, "shadowTechnique", GetShadowTechnique, SetShadowTechnique)
            .Label("影の付け方", "Shadow technique")
            .Enum({ EnumItem(ShadowTechnique::ShadowMap, "ShadowMap", "ShadowMap", "ShadowMap"), EnumItem(ShadowTechnique::RayTraced, "RayTraced", "RayTraced", "RayTraced") })
            .VisibleIf(isDirectional);
        ENGINE_PROPERTY(t, "shadowDistance", GetShadowDistance, SetShadowDistance)
            .Label("影の距離", "Shadow distance")
            .Speed(kShadowDistanceDragSpeed)
            .DragRange(kMinDebugShadowDistance, kMaxDebugShadowDistance).MinExclusive(0.0)
            .VisibleIf(isDirectional);
        // 0 は「影の距離と同じ」（レイの影のフレームだけ使う。T1 の形 M）
        ENGINE_PROPERTY(t, "vegetationShadowDistance", GetVegetationShadowDistance, SetVegetationShadowDistance)
            .Label("草木の影の距離", "Vegetation shadow distance")
            .Speed(kShadowDistanceDragSpeed)
            .DragRange(0.0, kMaxDebugShadowDistance)
            .VisibleIf(isDirectional);
        ENGINE_PROPERTY(t, "shadowStrength", GetShadowStrength, SetShadowStrength)
            .Label("影の強さ", "Shadow strength")
            .Speed(kShadowStrengthDragSpeed)
            .Range(0.0, 1.0)
            .VisibleIf(isDirectional);
        // 段の数は 1〜kMaxShadowCascadeCount の数を選ぶ欄
        std::vector<FieldEnumItem> cascadeCounts;
        for (std::uint32_t count = 1; count <= kMaxShadowCascadeCount; ++count) {
            const std::string text = std::to_string(count);
            cascadeCounts.push_back(EnumItem(count, text, text, text));
        }
        ENGINE_PROPERTY(t, "shadowCascadeCount", GetShadowCascadeCount, SetShadowCascadeCount)
            .Label("影の段の数", "Shadow cascades")
            .Enum(std::move(cascadeCounts))
            .VisibleIf(isDirectional);
        ENGINE_PROPERTY(t, "shadowDepthBias", GetShadowDepthBias, SetShadowDepthBias)
            .Label("影の深度のずらし", "Shadow depth bias")
            .Speed(kShadowBiasDragSpeed)
            .DragRange(0.0, kMaxDebugShadowBias).Min(0.0)
            .VisibleIf(isDirectional);
        ENGINE_PROPERTY(t, "shadowNormalBias", GetShadowNormalBias, SetShadowNormalBias)
            .Label("影の法線のずらし", "Shadow normal bias")
            .Speed(kShadowBiasDragSpeed)
            .DragRange(0.0, kMaxDebugShadowBias).Min(0.0)
            .VisibleIf(isDirectional);
    }

#if ENGINE_DEBUG_TOOLS
    void LightComponent::OnDebugGui(IDebugGui& gui) {
        // 値の欄は欄の表（Describe）が出す。ここは平行光源の確かめ用の切り替えだけ（段の境目と、どこまでが影の距離かを見る。セッターは無く、保存もコピーもしない）
        if (m_type != LightType::Directional) {
            return;
        }
        const DebugLanguage language = gui.GetLanguage();
        bool shouldShowShadowCascades = m_shouldShowShadowCascades;
        if (gui.Edit(SelectDebugText(language, "影の段を色で見る###Show shadow cascades", "Show shadow cascades"), shouldShowShadowCascades)) {
            m_shouldShowShadowCascades = shouldShowShadowCascades;
        }
    }

    void LightComponent::OnDebugDraw(DebugDraw& draw) const {
        if (m_type == LightType::Directional || !m_isDebugLinesEnabled) {
            return;
        }
        const Transform& transform = GetTransform();
        const Vector3 position = transform.GetWorldPosition();
        const Vector4 color = MakeRangeLineColor(m_color);
        if (m_type == LightType::Point) {
            draw.Sphere(position, m_range, color);
            return;
        }
        // スポット: 光るのは外側の円錐と範囲の球の重なりなので、円は前の向きに 範囲 × cos(半角) の所に、半径 範囲 × sin(半角) で描き、
        // 頂点から円への線の長さを範囲にする（どの角度でも、線は範囲の球の中に収まる）
        const Vector3 forward = transform.Forward().Normalized();
        const Vector3 right = transform.Right().Normalized();
        const Vector3 up = transform.Up().Normalized();
        const float halfAngle = m_spotAngle * 0.5f;
        const float cosHalf = std::cos(halfAngle);
        const float sinHalf = std::sin(halfAngle);
        const Vector3 discCenter = position + forward * (m_range * cosHalf);
        const float discRadius = m_range * sinHalf;
        const auto pointOnDisc = [&](float angle) { return discCenter + (right * std::cos(angle) + up * std::sin(angle)) * discRadius; };
        constexpr int kSegmentCount = DebugDraw::kCircleSegmentCount;
        for (int i = 0; i < kSegmentCount; ++i) {
            const float angle0 = 2.0f * Math::kPi * static_cast<float>(i) / static_cast<float>(kSegmentCount);
            const float angle1 = 2.0f * Math::kPi * static_cast<float>(i + 1) / static_cast<float>(kSegmentCount);
            draw.Line(pointOnDisc(angle0), pointOnDisc(angle1), color);
        }
        // 頂点から円への 4 本（右、上、左、下）
        for (int i = 0; i < 4; ++i) {
            draw.Line(position, pointOnDisc(0.5f * Math::kPi * static_cast<float>(i)), color);
        }
        // 球の帽子の弧（前と右の面、前と上の面。円の一方の端から 位置 + 前 × 範囲 を通って反対の端まで。中心は頂点、半径は範囲）
        constexpr int kArcSegmentCount = DebugDraw::kHalfCircleSegmentCount;
        for (const Vector3& side : { right, up }) {
            const auto pointOnArc = [&](float angle) { return position + (forward * std::cos(angle) + side * std::sin(angle)) * m_range; };
            for (int i = 0; i < kArcSegmentCount; ++i) {
                const float angle0 = -halfAngle + 2.0f * halfAngle * static_cast<float>(i) / static_cast<float>(kArcSegmentCount);
                const float angle1 = -halfAngle + 2.0f * halfAngle * static_cast<float>(i + 1) / static_cast<float>(kArcSegmentCount);
                draw.Line(pointOnArc(angle0), pointOnArc(angle1), color);
            }
        }
    }
#endif

    ENGINE_REGISTER_COMPONENT(LightComponent, "Rendering");
} // namespace Engine
