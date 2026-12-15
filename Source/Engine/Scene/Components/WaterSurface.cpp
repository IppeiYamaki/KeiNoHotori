#include "Engine/Scene/Components/WaterSurface.h"

#include <algorithm>
#include <atomic>
#include <cmath>

#include "Engine/Render/RenderQueue.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Assert.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

namespace {
    /// @brief インスペクターのドラッグの速さ。
    constexpr float kLookDragSpeed = 0.01f;
    constexpr float kMeterDragSpeed = 0.05f;
    constexpr float kMaxClarity = 100.0f;
    constexpr float kMaxWaveScale = 100.0f;
    constexpr float kMaxStrength = 4.0f;
    constexpr float kMaxEdgeBlendDepth = 10.0f;
} // namespace

namespace Engine {
    namespace {
        /// @brief Component ごとの番号の元（WaterPass が、GPU の点の写しの持ち主を見分けるため）。
        std::atomic<std::uint64_t> g_nextWaterId{ 1 };

        [[nodiscard]] bool IsColor01(const Vector3& color) {
            return std::isfinite(color.x) && std::isfinite(color.y) && std::isfinite(color.z) && color.x >= 0.0f && color.y >= 0.0f && color.z >= 0.0f && color.x <= 1.0f &&
                color.y <= 1.0f && color.z <= 1.0f;
        }

        [[nodiscard]] bool IsFiniteInRange(float value, float minValue, float maxValue) { return std::isfinite(value) && value >= minValue && value <= maxValue; }

        [[nodiscard]] bool IsUsableLook(const WaterLook& look) {
            return IsColor01(look.m_shallowColor) && IsColor01(look.m_deepColor) && IsFiniteInRange(look.m_clarity, 0.01f, kMaxClarity) &&
                IsFiniteInRange(look.m_waveStrength, 0.0f, kMaxStrength) && IsFiniteInRange(look.m_waveScale, 0.01f, kMaxWaveScale) &&
                IsFiniteInRange(look.m_foamStrength, 0.0f, kMaxStrength) && IsFiniteInRange(look.m_reflectionStrength, 0.0f, 1.0f) &&
                IsFiniteInRange(look.m_edgeBlendDepth, 0.01f, kMaxEdgeBlendDepth);
        }
    } // namespace

    WaterSurface::WaterSurface() : m_waterId(g_nextWaterId.fetch_add(1, std::memory_order_relaxed)), m_samples(std::make_shared<std::vector<WaterSample>>()) {}

    WaterSurface::~WaterSurface() = default;

    void WaterSurface::Describe(TypeBuilder<WaterSurface>& t) {
        ENGINE_PROPERTY(t, "shallowColor", GetShallowColor, SetShallowColor).Label("浅い所の色", "Shallow color").Color();
        ENGINE_PROPERTY(t, "deepColor", GetDeepColor, SetDeepColor).Label("深い所の色", "Deep color").Color();
        ENGINE_PROPERTY(t, "clarity", GetClarity, SetClarity).Label("透けて見える深さ（m）", "Clarity (m)").Speed(kMeterDragSpeed).Range(0.01, kMaxClarity);
        ENGINE_PROPERTY(t, "waveStrength", GetWaveStrength, SetWaveStrength).Label("さざ波の強さ", "Wave strength").Speed(kLookDragSpeed).Range(0.0, kMaxStrength);
        ENGINE_PROPERTY(t, "waveScale", GetWaveScale, SetWaveScale).Label("さざ波の大きさ（m）", "Wave scale (m)").Speed(kMeterDragSpeed).Range(0.01, kMaxWaveScale);
        ENGINE_PROPERTY(t, "foamStrength", GetFoamStrength, SetFoamStrength).Label("泡の強さ", "Foam strength").Speed(kLookDragSpeed).Range(0.0, kMaxStrength);
        ENGINE_PROPERTY(t, "reflectionStrength", GetReflectionStrength, SetReflectionStrength).Label("反射の強さ", "Reflection strength").Speed(kLookDragSpeed).Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "edgeBlendDepth", GetEdgeBlendDepth, SetEdgeBlendDepth).Label("水際の溶け込みの深さ（m）", "Edge blend depth (m)").Speed(kLookDragSpeed).Range(0.01, kMaxEdgeBlendDepth);
    }

    bool WaterSurface::SetGrid(const WaterGridDesc& grid) {
        const bool isValid = IsValidWaterGridDesc(grid);
        ENGINE_ASSERT(isValid, "A water grid needs a finite origin, a cell size above 0, and 2 to kWaterGridMaxSize points on each side.");
        if (!isValid) {
            return false;
        }
        m_grid = grid;
        // 前のフレームの描く要求が前の点を持っていてもよいように、新しい配列にする
        m_samples = std::make_shared<std::vector<WaterSample>>(static_cast<std::size_t>(grid.m_width) * grid.m_height);
        ++m_revision;
        return true;
    }

    bool WaterSurface::SetSamples(std::span<const WaterSample> samples) {
        const bool isValid = IsValidWaterGridDesc(m_grid) && samples.size() == static_cast<std::size_t>(m_grid.m_width) * m_grid.m_height;
        ENGINE_ASSERT(isValid, "WaterSurface::SetSamples needs width x height samples of the current grid.");
        if (!isValid) {
            return false;
        }
        EditSamples().assign(samples.begin(), samples.end());
        ++m_revision;
        return true;
    }

    bool WaterSurface::SetSampleRows(std::uint32_t firstRow, std::span<const WaterSample> rows) {
        const bool isValid = IsValidWaterGridDesc(m_grid) && !rows.empty() && rows.size() % m_grid.m_width == 0 &&
            static_cast<std::size_t>(firstRow) + rows.size() / m_grid.m_width <= m_grid.m_height;
        ENGINE_ASSERT(isValid, "WaterSurface::SetSampleRows needs whole rows inside the current grid.");
        if (!isValid) {
            return false;
        }
        std::vector<WaterSample>& samples = EditSamples();
        std::copy(rows.begin(), rows.end(), samples.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(firstRow) * m_grid.m_width));
        ++m_revision;
        return true;
    }

    std::span<const WaterSample> WaterSurface::GetSamples() const { return *m_samples; }

    void WaterSurface::SetHeightQuery(WaterHeightQuery query) { m_heightQuery = std::move(query); }

    std::optional<float> WaterSurface::FindSurfaceHeight(float x, float z) const {
        if (m_gpuSamplesSrvIndex != 0) {
            return m_heightQuery ? m_heightQuery(Vector3(x, 0.0f, z)) : std::nullopt;
        }
        return SampleWaterSurfaceHeight(m_grid, *m_samples, x, z);
    }

    void WaterSurface::SetLook(const WaterLook& look) {
        const bool isValid = IsUsableLook(look);
        ENGINE_ASSERT(isValid, "A water look has colors in [0, 1], a clarity, a wave scale and an edge blend depth above 0, and strengths of 0 or above (reflection up to 1).");
        if (isValid) {
            m_look = look;
        }
    }

    void WaterSurface::SetShallowColor(const Vector3& color) {
        WaterLook look = m_look;
        look.m_shallowColor = color;
        SetLook(look);
    }

    void WaterSurface::SetDeepColor(const Vector3& color) {
        WaterLook look = m_look;
        look.m_deepColor = color;
        SetLook(look);
    }

    void WaterSurface::SetClarity(float meters) {
        WaterLook look = m_look;
        look.m_clarity = meters;
        SetLook(look);
    }

    void WaterSurface::SetWaveStrength(float strength) {
        WaterLook look = m_look;
        look.m_waveStrength = strength;
        SetLook(look);
    }

    void WaterSurface::SetWaveScale(float meters) {
        WaterLook look = m_look;
        look.m_waveScale = meters;
        SetLook(look);
    }

    void WaterSurface::SetFoamStrength(float strength) {
        WaterLook look = m_look;
        look.m_foamStrength = strength;
        SetLook(look);
    }

    void WaterSurface::SetReflectionStrength(float strength) {
        WaterLook look = m_look;
        look.m_reflectionStrength = strength;
        SetLook(look);
    }

    void WaterSurface::SetEdgeBlendDepth(float meters) {
        WaterLook look = m_look;
        look.m_edgeBlendDepth = meters;
        SetLook(look);
    }

    void WaterSurface::Update(float deltaTime) {
        if (std::isfinite(deltaTime) && deltaTime > 0.0f) {
            // 模様は 1 時間ごとに巻き戻す（float の桁を保つ。模様の周期より十分長いので、継ぎ目は 1 時間に 1 回だけ）
            m_time = std::fmod(m_time + deltaTime, 3600.0f);
        }
    }

    void WaterSurface::Submit(RenderQueue& queue) const {
        if (!IsValidWaterGridDesc(m_grid)) {
            return;
        }
        WaterItem item;
        item.m_waterId = m_waterId;
        item.m_revision = m_revision;
        item.m_grid = m_grid;
        item.m_samples = m_samples;
        item.m_gpuSamplesSrvIndex = m_gpuSamplesSrvIndex;
        item.m_look = m_look;
        item.m_time = m_time;
        queue.SubmitWater(item);
    }

    std::vector<WaterSample>& WaterSurface::EditSamples() {
        if (m_samples.use_count() > 1) {
            m_samples = std::make_shared<std::vector<WaterSample>>(*m_samples);
        }
        return *m_samples;
    }

    void WaterSurface::RegisterWaterSurface() {
        if (m_wetnessId != 0) {
            return;
        }
        m_wetnessId = GetScene().GetWetness().AddWaterSurface([this](const Vector3& point) { return FindSurfaceHeight(point.x, point.z); });
    }

    void WaterSurface::UnregisterWaterSurface() {
        if (m_wetnessId == 0) {
            return;
        }
        GetScene().GetWetness().RemoveWaterSurface(m_wetnessId);
        m_wetnessId = 0;
    }

    void WaterSurface::OnStart() { RegisterWaterSurface(); }

    void WaterSurface::OnEnable() { RegisterWaterSurface(); }

    void WaterSurface::OnDisable() { UnregisterWaterSurface(); }

    void WaterSurface::OnDestroy() { UnregisterWaterSurface(); }

    ENGINE_REGISTER_COMPONENT(WaterSurface, "Rendering");
} // namespace Engine
