#include "Engine/Scene/Components/Waterfall.h"

#include <algorithm>
#include <cmath>

#include "Engine/Render/RenderQueue.h"
#include "Engine/Scene/Reflection/ComponentRegistration.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Render/DebugDraw.h"
#include "Engine/Utility/Math/Vector4.h"
#endif

namespace Engine {
    namespace {
        constexpr float kPositionDragSpeed = 0.05f; ///< 位置の欄のドラッグの速さ
        constexpr float kLookDragSpeed = 0.01f;     ///< 見た目の欄のドラッグの速さ
        constexpr float kMinStreakScale = 0.1f;     ///< 筋の大きさの倍率の下限
#if ENGINE_DEBUG_TOOLS
        constexpr Vector4 kGuideColor(0.55f, 0.8f, 1.0f, 1.0f); ///< 落ち口と道の線の色（薄い水色）
        constexpr int kGuideSegments = 12;                      ///< 道の折れ線の区間の数
#endif

        [[nodiscard]] bool IsColor01(const Vector3& color) {
            return IsFinite(color) && color.x >= 0.0f && color.y >= 0.0f && color.z >= 0.0f && color.x <= 1.0f && color.y <= 1.0f && color.z <= 1.0f;
        }

        [[nodiscard]] bool IsInRange(float value, float minValue, float maxValue) { return std::isfinite(value) && value >= minValue && value <= maxValue; }

        [[nodiscard]] bool IsUsableLook(const WaterfallLook& look) {
            return IsColor01(look.m_color) && IsInRange(look.m_streakScale, kMinStreakScale, Waterfall::kMaxStrength) &&
                IsInRange(look.m_foamStrength, 0.0f, Waterfall::kMaxStrength) && IsInRange(look.m_sprayStrength, 0.0f, Waterfall::kMaxStrength) &&
                IsInRange(look.m_mistStrength, 0.0f, Waterfall::kMaxStrength) && IsInRange(look.m_density, 0.0f, 1.0f);
        }
    } // namespace

    Waterfall::Waterfall() {
        // 付けたままで見える既定（幅 2 m、落差 3 m）
        m_desc.m_lipStart = Vector3(-1.0f, 3.0f, 0.0f);
        m_desc.m_lipEnd = Vector3(1.0f, 3.0f, 0.0f);
        m_desc.m_poolHeight = 0.0f;
        m_desc.m_amount = 1.0f;
    }

    Waterfall::~Waterfall() = default;

    void Waterfall::Describe(TypeBuilder<Waterfall>& t) {
        ENGINE_PROPERTY(t, "lipStart", GetLipStart, SetLipStart).Label("落ち口の始まり", "Lip start").Speed(kPositionDragSpeed);
        ENGINE_PROPERTY(t, "lipEnd", GetLipEnd, SetLipEnd).Label("落ち口の終わり", "Lip end").Speed(kPositionDragSpeed);
        ENGINE_PROPERTY(t, "direction", GetDirection, SetDirection).Label("落ちる向き（0 で線に直交）", "Direction (0 = across the lip)").Speed(kLookDragSpeed);
        ENGINE_PROPERTY(t, "poolHeight", GetPoolHeight, SetPoolHeight).Label("滝つぼの水面の高さ", "Pool height").Speed(kPositionDragSpeed);
        ENGINE_PROPERTY(t, "amount", GetAmount, SetAmount).Label("量", "Amount").Range(0.0, 1.0).Speed(kLookDragSpeed);
        ENGINE_PROPERTY(t, "color", GetColor, SetColor).Label("白い水の色", "Water color").Color();
        ENGINE_PROPERTY(t, "streakScale", GetStreakScale, SetStreakScale).Label("筋の大きさ", "Streak scale").Range(kMinStreakScale, kMaxStrength).Speed(kLookDragSpeed);
        ENGINE_PROPERTY(t, "foamStrength", GetFoamStrength, SetFoamStrength).Label("滝つぼの泡の強さ", "Pool foam strength").Range(0.0, kMaxStrength).Speed(kLookDragSpeed);
        ENGINE_PROPERTY(t, "sprayStrength", GetSprayStrength, SetSprayStrength).Label("しぶきの多さ", "Spray strength").Range(0.0, kMaxStrength).Speed(kLookDragSpeed);
        ENGINE_PROPERTY(t, "mistStrength", GetMistStrength, SetMistStrength).Label("霧の多さ", "Mist strength").Range(0.0, kMaxStrength).Speed(kLookDragSpeed);
        ENGINE_PROPERTY(t, "density", GetDensity, SetDensity).Label("覆いの濃さ", "Curtain density").Range(0.0, 1.0).Speed(kLookDragSpeed);
    }

    void Waterfall::SetDesc(const WaterfallDesc& desc) {
        const bool isValid = IsFinite(desc.m_lipStart) && IsFinite(desc.m_lipEnd) && IsFinite(desc.m_direction) && std::isfinite(desc.m_poolHeight) && !std::isnan(desc.m_amount);
        ENGINE_ASSERT(isValid, "Waterfall::SetDesc needs finite positions, direction and pool height, and an amount that is not NaN.");
        if (!isValid) {
            return;
        }
        m_desc = desc;
        m_desc.m_amount = std::clamp(desc.m_amount, 0.0f, 1.0f);
    }

    void Waterfall::SetLipStart(const Vector3& position) {
        WaterfallDesc desc = m_desc;
        desc.m_lipStart = position;
        SetDesc(desc);
    }

    void Waterfall::SetLipEnd(const Vector3& position) {
        WaterfallDesc desc = m_desc;
        desc.m_lipEnd = position;
        SetDesc(desc);
    }

    void Waterfall::SetDirection(const Vector3& direction) {
        WaterfallDesc desc = m_desc;
        desc.m_direction = direction;
        SetDesc(desc);
    }

    void Waterfall::SetPoolHeight(float height) {
        WaterfallDesc desc = m_desc;
        desc.m_poolHeight = height;
        SetDesc(desc);
    }

    void Waterfall::SetAmount(float amount) {
        WaterfallDesc desc = m_desc;
        desc.m_amount = amount;
        SetDesc(desc);
    }

    void Waterfall::SetLook(const WaterfallLook& look) {
        const bool isValid = IsUsableLook(look);
        ENGINE_ASSERT(isValid, "Waterfall look needs colors in 0 to 1, a streak scale in 0.1 to 4, strengths in 0 to 4, and a density in 0 to 1.");
        if (isValid) {
            m_look = look;
        }
    }

    void Waterfall::SetColor(const Vector3& color) {
        WaterfallLook look = m_look;
        look.m_color = color;
        SetLook(look);
    }

    void Waterfall::SetStreakScale(float scale) {
        WaterfallLook look = m_look;
        look.m_streakScale = scale;
        SetLook(look);
    }

    void Waterfall::SetFoamStrength(float strength) {
        WaterfallLook look = m_look;
        look.m_foamStrength = strength;
        SetLook(look);
    }

    void Waterfall::SetSprayStrength(float strength) {
        WaterfallLook look = m_look;
        look.m_sprayStrength = strength;
        SetLook(look);
    }

    void Waterfall::SetMistStrength(float strength) {
        WaterfallLook look = m_look;
        look.m_mistStrength = strength;
        SetLook(look);
    }

    void Waterfall::SetDensity(float density) {
        WaterfallLook look = m_look;
        look.m_density = density;
        SetLook(look);
    }

    void Waterfall::Update(float deltaTime) {
        if (std::isfinite(deltaTime) && deltaTime > 0.0f) {
            // 模様は 1 時間ごとに巻き戻す（float の桁を保つ。WaterSurface と同じ）
            m_time = std::fmod(m_time + deltaTime, 3600.0f);
        }
    }

    void Waterfall::Submit(RenderQueue& queue) const {
        const std::optional<WaterfallShape> shape = ComputeShape();
        if (!shape || !(shape->m_amount > 0.0f)) {
            return;
        }
        WaterfallItem item;
        item.m_shape = *shape;
        item.m_look = m_look;
        item.m_time = m_time;
        queue.SubmitWaterfall(item);
    }

#if ENGINE_DEBUG_TOOLS
    void Waterfall::OnDebugDraw(DebugDraw& draw) const {
        draw.Line(m_desc.m_lipStart, m_desc.m_lipEnd, kGuideColor);
        const std::optional<WaterfallShape> shape = ComputeShape();
        if (!shape) {
            return;
        }
        for (const float across : { -1.0f, 0.0f, 1.0f }) {
            Vector3 previous = EvaluateWaterfallPoint(*shape, across, 0.0f);
            for (int segment = 1; segment <= kGuideSegments; ++segment) {
                const Vector3 next = EvaluateWaterfallPoint(*shape, across, static_cast<float>(segment) / static_cast<float>(kGuideSegments));
                draw.Line(previous, next, kGuideColor);
                previous = next;
            }
        }
    }
#endif

    ENGINE_REGISTER_COMPONENT(Waterfall, "Rendering");
} // namespace Engine
