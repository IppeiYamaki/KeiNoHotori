#include "Engine/Scene/Components/TerrainComponent.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <string>
#include <utility>

#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GpuCompute.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Terrain/TerrainMeshSet.h"
#include "Engine/Graphics/Terrain/TerrainSurfaceMaps.h"
#include "Engine/Graphics/Terrain/TerrainValueLayer.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Scene/Components/CameraComponent.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/QualitySettings.h"
#include "Engine/Scene/Reflection/ComponentRegistration.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Scene/WetnessSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace Engine {
    namespace {
        // 濡れの仕組み（wt1）の地形の値（どれも自分で決めた値）
        constexpr float kTerrainRainWettingTime = 30.0f; ///< 雨の強さ 1 で、地形の全体が濡れきる秒
        constexpr float kTerrainDryingTime = 120.0f;     ///< 地形の全体と濡れの絵が、濡れ 1 から乾ききる秒
        constexpr float kWaterEdgeCheckInterval = 0.5f;  ///< 水辺を見る間（秒）
        constexpr float kRainAreaWetInterval = 1.0f;     ///< 雨の降る場所の枡を濡らす間（秒。1 回の量が絵の 1 段より大きくなる長さ。天気の見た目の w1）
        constexpr float kWaterEdgeWetHeight = 0.3f;      ///< 水面より、この高さ（m）まで上の地面も濡れきりにする（波と毛管の分）
        constexpr float kWaterEdgeRewetBelow = 0.9f;     ///< 水辺の枡は、濡れがこれより下がってから濡れきりに戻す（濡れきった枡を毎回書き直して写さない）

        /// @brief 段を下げる距離として使えるか（有限の 0 以上で、小さい順）。
        [[nodiscard]] bool AreValidLodDistances(const std::array<float, kTerrainLodCount - 1>& distances) {
            return std::all_of(distances.begin(), distances.end(), [](float distance) { return std::isfinite(distance) && distance >= 0.0f; }) &&
                   std::is_sorted(distances.begin(), distances.end());
        }

        /// @brief 欄の表の、距離の欄の動かす速さとドラッグの上限（m）。
        constexpr float kLodDistanceDragSpeed = 1.0f;
        constexpr float kMaxLodDistanceDrag = 10000.0f;
        /// @brief 欄の表の、0〜1 の値（重ね表示の濃さ、濡れ、雪）の欄の動かす速さ。
        constexpr float kUnitValueDragSpeed = 0.01f;

        /// @brief 段 index の距離を distance にした並び（前の段は小さく、後ろの段は大きく押して、小さい順を保つ。負と NaN と無限は 0）。
        /// @note  欄の表は 1 つずつ入れるので、読み込みの途中で並びが崩れて断られないように押す（小さい順の並びを順に入れると、元の並びになる）。
        [[nodiscard]] std::array<float, kTerrainLodCount - 1> PushLodDistance(std::array<float, kTerrainLodCount - 1> distances, std::size_t index, float distance) {
            const float value = std::isfinite(distance) ? std::max(distance, 0.0f) : 0.0f;
            distances[index] = value;
            for (std::size_t i = 0; i < index; ++i) {
                distances[i] = std::min(distances[i], value);
            }
            for (std::size_t i = index + 1; i < distances.size(); ++i) {
                distances[i] = std::max(distances[i], value);
            }
            return distances;
        }
    } // namespace

    TerrainComponent::TerrainComponent() = default;

    TerrainComponent::~TerrainComponent() = default;

    void TerrainComponent::SetTerrain(std::shared_ptr<const TerrainHeightField> field, std::shared_ptr<const TerrainMeshSet> meshes) {
        // 塊の数は、Mesh の組を作ったときの塊の大きさ（m_chunkCellCount）で数える
        const bool isMatched = field != nullptr && meshes != nullptr && IsValidTerrainChunkCellCount(meshes->m_chunkCellCount) &&
                               meshes->m_chunkCountX == GetTerrainChunkCountX(*field, meshes->m_chunkCellCount) &&
                               meshes->m_chunkCountZ == GetTerrainChunkCountZ(*field, meshes->m_chunkCellCount) && meshes->m_meshes.size() == meshes->GetChunkCount() &&
                               meshes->m_bounds.size() == meshes->GetChunkCount();
        if (!isMatched) {
            ENGINE_LOG_ERROR(std::format("failed: terrain height field and mesh set do not match (field {}, mesh set {}); the terrain was cleared.",
                field != nullptr ? std::format("{} x {} cells", field->GetCellCountX(), field->GetCellCountZ()) : std::string("null"),
                meshes != nullptr ? std::format("{} x {} chunks of {} cells, {} meshes", meshes->m_chunkCountX, meshes->m_chunkCountZ, meshes->m_chunkCellCount, meshes->m_meshes.size())
                                  : std::string("null")));
            ClearTerrain();
            return;
        }
        m_field = std::move(field);
        m_meshes = std::move(meshes);
        m_chunkLods.assign(m_meshes->GetChunkCount(), 0);
        m_chunkMaxLods.clear(); // 塊の並びが変わるので、前の地形の上限は外す
        m_walkableLayer.reset(); // 前の地形の歩ける範囲の層も外す
        ReplaceSurfaceMaps(nullptr); // 前の地形の重みと重ね表示の絵も外す（枡の数が変わる。層の値は地形によらないので残す）
    }

    void TerrainComponent::ClearTerrain() {
        m_field.reset();
        m_meshes.reset();
        m_chunkLods.clear();
        m_chunkMaxLods.clear();
        m_walkableLayer.reset();
        ReplaceSurfaceMaps(nullptr);
    }

    void TerrainComponent::ClearCustomParameters() {
        m_materialWriter.Release();
        m_hasCustomParameters = false;
    }

    void TerrainComponent::SetMaterial(std::shared_ptr<Material> material) {
        if (material == m_material) {
            return;
        }
        // 前の Material の自由欄に、地形の値（絵と層のバッファの枡の番号）を残さない（その Material を後で別の物が使っても、返した枡を読まない。FW12-GPU-001）。
        // 前に書いてあったなら、新しい Material にも、その場で書く（Debug の停止の間は LateUpdate が呼ばれないので、次の SyncSurface を待たない）
        const bool wasSynced = m_hasCustomParameters;
        ClearCustomParameters();
        m_material = std::move(material);
        m_materialWriter.Attach(m_material);
        if (wasSynced) {
            SyncSurface();
        }
    }

    void TerrainComponent::ReplaceSurfaceMaps(std::shared_ptr<TerrainSurfaceMaps> maps) {
        if (maps == m_surfaceMaps) {
            return;
        }
        // 前の絵の枡の番号を Material の自由欄に書いてあったなら、その場で書き直す（新しい絵の番号か、絵が無くなったなら 0。前の絵は、ここで手放されうるので、
        // 次の LateUpdate を待たない。Debug の停止の間は LateUpdate が呼ばれない）
        const bool wasSynced = m_hasCustomParameters;
        m_surfaceMaps = std::move(maps);
        if (wasSynced) {
            SyncSurface();
        }
    }

    void TerrainComponent::SetSurfaceMaps(std::shared_ptr<TerrainSurfaceMaps> maps) {
        if (maps == nullptr) {
            ReplaceSurfaceMaps(nullptr);
            return;
        }
        // 1 枡 1 画素（枡の数 = 点の数 − 1）
        const bool isMatched = m_field != nullptr && maps->IsCreated() && maps->GetWidth() == m_field->GetSampleCountX() - 1 && maps->GetHeight() == m_field->GetSampleCountZ() - 1;
        if (!isMatched) {
            ENGINE_LOG_ERROR(std::format("failed: terrain surface maps ({} x {} texels) do not match the height field ({}); the maps were cleared.", maps->GetWidth(), maps->GetHeight(),
                m_field != nullptr ? std::format("{} x {} cells", m_field->GetSampleCountX() - 1, m_field->GetSampleCountZ() - 1) : std::string("no terrain")));
            ReplaceSurfaceMaps(nullptr);
            return;
        }
        ReplaceSurfaceMaps(std::move(maps));
    }

    void TerrainComponent::SetLayers(std::span<const TerrainLayerDesc> layers) {
        if (layers.size() > kTerrainMaxLayerCount) {
            ENGINE_LOG_ERROR(std::format("failed: terrain layer count {} exceeds the maximum {}; the layers were not changed.", layers.size(), kTerrainMaxLayerCount));
            return;
        }
        m_layers.assign(layers.begin(), layers.end());
    }

    void TerrainComponent::SetLayer(std::uint32_t index, const TerrainLayerDesc& layer) {
        const bool isInside = index < m_layers.size();
        ENGINE_ASSERT(isInside, "Terrain layer index is out of range.");
        if (isInside) {
            m_layers[index] = layer;
        }
    }

    bool TerrainComponent::HasGpuLayers() const { return m_gpuLayerCount > 0 && m_layerBuffer != nullptr && m_surfaceMaps != nullptr && m_surfaceMaps->HasTextures(); }

    TerrainTexelMap* TerrainComponent::FindWeightMapForWrite(std::uint32_t mapIndex) const {
        // 置いた後に、ゲームが手放した（Destroy した）絵には書かない（CPU の写しが空なので、添字で引けない）
        const bool hasMaps = m_surfaceMaps != nullptr && m_surfaceMaps->IsCreated();
        if (!hasMaps || mapIndex >= kTerrainWeightMapCount) {
            ENGINE_LOG_ERROR(std::format("failed: terrain layer weights cannot be written ({}, weight map index {} of {}).", hasMaps ? "surface maps are set" : "no surface maps",
                mapIndex, kTerrainWeightMapCount));
            return nullptr;
        }
        return &m_surfaceMaps->GetWeightMap(mapIndex);
    }

    TerrainTexelMap* TerrainComponent::FindOverlayMapForWrite() const {
        if (m_surfaceMaps == nullptr || !m_surfaceMaps->IsCreated()) {
            ENGINE_LOG_ERROR("failed: terrain overlay cannot be written (no surface maps).");
            return nullptr;
        }
        return &m_surfaceMaps->GetOverlayMap();
    }

    bool TerrainComponent::WriteLayerWeights(std::uint32_t mapIndex, const TerrainTexelRect& rect, std::span<const TerrainTexel> texels) {
        TerrainTexelMap* const map = FindWeightMapForWrite(mapIndex);
        return map != nullptr && map->Write(rect, texels);
    }

    bool TerrainComponent::FillLayerWeights(std::uint32_t mapIndex, const TerrainTexelRect& rect, TerrainTexel texel) {
        TerrainTexelMap* const map = FindWeightMapForWrite(mapIndex);
        return map != nullptr && map->Fill(rect, texel);
    }

    bool TerrainComponent::WriteOverlay(const TerrainTexelRect& rect, std::span<const TerrainTexel> texels) {
        TerrainTexelMap* const map = FindOverlayMapForWrite();
        return map != nullptr && map->Write(rect, texels);
    }

    bool TerrainComponent::FillOverlay(const TerrainTexelRect& rect, TerrainTexel texel) {
        TerrainTexelMap* const map = FindOverlayMapForWrite();
        return map != nullptr && map->Fill(rect, texel);
    }

    void TerrainComponent::SetOverlayStrength(float strength) { m_overlayStrength = std::isfinite(strength) ? std::clamp(strength, 0.0f, 1.0f) : 0.0f; }

    void TerrainComponent::SetLayerDetailDistance(float distance) { m_layerDetailDistance = std::isfinite(distance) ? std::max(distance, 0.0f) : 0.0f; }

    void TerrainComponent::SetWetness(float wetness) { m_wetness = std::isfinite(wetness) ? std::clamp(wetness, 0.0f, 1.0f) : 0.0f; }

    void TerrainComponent::SetSnow(float snow) { m_snow = std::isfinite(snow) ? std::clamp(snow, 0.0f, 1.0f) : 0.0f; }

    void TerrainComponent::SetColorVariation(float strength) { m_colorVariation = std::isfinite(strength) ? std::clamp(strength, 0.0f, 1.0f) : 0.0f; }

    void TerrainComponent::SetColorVariationSize(float size) {
        if (std::isfinite(size) && size > 0.0f) {
            m_colorVariationSize = size;
        }
    }

    void TerrainComponent::SetGrain(float strength) { m_grain = std::isfinite(strength) ? std::clamp(strength, 0.0f, 1.0f) : 0.0f; }

    void TerrainComponent::SetGrainSize(float size) {
        if (std::isfinite(size) && size > 0.0f) {
            m_grainSize = size;
        }
    }

    void TerrainComponent::OnStart() {
        RegisterSplashListener();
        SyncSurface();
    }

    void TerrainComponent::OnEnable() { RegisterSplashListener(); }

    void TerrainComponent::OnDisable() { UnregisterSplashListener(); }

    void TerrainComponent::OnDestroy() {
        UnregisterSplashListener();
        ClearCustomParameters();
    }

    void TerrainComponent::RegisterSplashListener() {
        // しぶきを聞く口（濡れの絵に足す。濡れの仕組みの wt1）。2 回は足さない
        if (m_splashListenerId == 0) {
            m_splashListenerId = GetScene().GetWetness().AddSplashListener([this](const Vector3& center, float radius, float amount) { ApplyWetnessSplash(center, radius, amount); });
        }
    }

    void TerrainComponent::UnregisterSplashListener() {
        GetScene().GetWetness().RemoveSplashListener(m_splashListenerId);
        m_splashListenerId = 0;
    }

    float TerrainComponent::GetWetnessMapValue(std::uint32_t x, std::uint32_t z) const {
        if (m_surfaceMaps == nullptr || !m_surfaceMaps->IsCreated() || x >= m_surfaceMaps->GetWidth() || z >= m_surfaceMaps->GetHeight()) {
            return 0.0f;
        }
        const TerrainTexel texel = m_surfaceMaps->GetWetnessMap().GetTexels()[static_cast<std::size_t>(z) * m_surfaceMaps->GetWidth() + x];
        return std::clamp(static_cast<float>(texel.m_r) / kTerrainWetnessLevelsPerUnit - m_wetnessDryOffset, 0.0f, 1.0f);
    }

    void TerrainComponent::UpdateWetness(float deltaTime) {
        // 雨の全体の値（Wetness の Component と同じ形。雨が当たる間は上がるだけ、止むと乾くだけ）
        const WetnessSystem& system = GetScene().GetWetness();
        // 雨の降る場所がある間は、全体には降らない（場所の円の枡だけを、下の ApplyRainAreaWetness で濡らす。天気の見た目の w1）
        const float rain = system.HasRainAreas() ? 0.0f : system.GetRainIntensity();
        const float rainChange = rain > 0.0f ? rain * deltaTime / kTerrainRainWettingTime : -deltaTime / kTerrainDryingTime;
        m_rainWetness = std::clamp(m_rainWetness + rainChange, 0.0f, 1.0f);
        if (m_surfaceMaps == nullptr || !m_surfaceMaps->IsCreated()) {
            return;
        }
        // 濡れの絵は、乾いた分を進めるだけで乾く（絵は書き直さない）。1 に着いたら、絵の全部から 1 を引いて戻す
        m_wetnessDryOffset += deltaTime / kTerrainDryingTime;
        if (m_wetnessDryOffset >= 1.0f) {
            RebaseWetnessMap();
        }
        // 水辺は、水面の口があるときだけ、決まった間ごとに見る（枡ごとに口を問うので、毎フレームは見ない）
        m_waterCheckElapsed += deltaTime;
        if (m_waterCheckElapsed >= kWaterEdgeCheckInterval && system.HasWaterSurfaces()) {
            m_waterCheckElapsed = 0.0f;
            MarkWaterEdgeWetness();
        }
        // 雨の降る場所の枡は、決まった間ごとに、その間の分をまとめて濡らす（毎フレームの量は絵の 1 段より小さく、丸めで消える）
        if (system.HasRainAreas()) {
            m_rainAreaElapsed += deltaTime;
            if (m_rainAreaElapsed >= kRainAreaWetInterval) {
                ApplyRainAreaWetness(m_rainAreaElapsed);
                m_rainAreaElapsed = 0.0f;
            }
        }
        else {
            m_rainAreaElapsed = 0.0f;
        }
    }

    void TerrainComponent::ApplyRainAreaWetness(float elapsed) {
        // 雨の当たる間は乾かない（全体の雨の濡れと同じ形）ので、乾いた分の進みも打ち消す。縁は割合を掛けるので、外へ行くほど乾く側に寄る
        for (const RainArea& area : GetScene().GetWetness().GetRainAreas()) {
            if (area.m_intensity > 0.0f) {
                ApplyWetnessCircle(area.m_center, area.m_radius, area.m_edgeWidth, elapsed * (area.m_intensity / kTerrainRainWettingTime + 1.0f / kTerrainDryingTime));
            }
        }
    }

    void TerrainComponent::ApplyWetnessSplash(const Vector3& center, float radius, float amount) { ApplyWetnessCircle(center, radius, 0.0f, amount); }

    void TerrainComponent::ApplyWetnessCircle(const Vector3& center, float radius, float edgeWidth, float amount) {
        if (m_field == nullptr || m_surfaceMaps == nullptr || !m_surfaceMaps->IsCreated() || amount == 0.0f) {
            return;
        }
        // 枡の真ん中（ローカル）が、中心から水平の距離で半径の中の枡に足す（重ねる絵の枡と、高さの格子の枡は同じ）
        const Vector3 local = center - GetOrigin();
        const float cellSize = m_field->GetCellSize();
        const std::uint32_t width = m_surfaceMaps->GetWidth();
        const std::uint32_t height = m_surfaceMaps->GetHeight();
        const auto toCell = [cellSize](float value, std::uint32_t count) {
            return static_cast<std::uint32_t>(std::clamp(std::floor(value / cellSize), 0.0f, static_cast<float>(count - 1)));
        };
        if (local.x + radius < 0.0f || local.z + radius < 0.0f || local.x - radius > static_cast<float>(width) * cellSize || local.z - radius > static_cast<float>(height) * cellSize) {
            return;
        }
        const TerrainTexelRect rect{ toCell(local.x - radius, width), toCell(local.z - radius, height), 0, 0 };
        const std::uint32_t maxX = toCell(local.x + radius, width);
        const std::uint32_t maxZ = toCell(local.z + radius, height);
        TerrainTexelRect area = rect;
        area.m_width = maxX - rect.m_x + 1;
        area.m_height = maxZ - rect.m_y + 1;
        TerrainTexelMap& map = m_surfaceMaps->GetWetnessMap();
        const std::span<const TerrainTexel> texels = map.GetTexels();
        std::vector<TerrainTexel> written(static_cast<std::size_t>(area.m_width) * area.m_height);
        bool hasChanged = false;
        const float radiusSquared = radius * radius;
        for (std::uint32_t z = 0; z < area.m_height; ++z) {
            for (std::uint32_t x = 0; x < area.m_width; ++x) {
                const std::uint32_t cellX = area.m_x + x;
                const std::uint32_t cellZ = area.m_y + z;
                TerrainTexel texel = texels[static_cast<std::size_t>(cellZ) * width + cellX];
                const float dx = (static_cast<float>(cellX) + 0.5f) * cellSize - local.x;
                const float dz = (static_cast<float>(cellZ) + 0.5f) * cellSize - local.z;
                if (dx * dx + dz * dz <= radiusSquared) {
                    const float wetness = std::clamp(static_cast<float>(texel.m_r) / kTerrainWetnessLevelsPerUnit - m_wetnessDryOffset, 0.0f, 1.0f);
                    // 縁の割合（縁の幅が 0 なら 1。雨の降る場所の縁で弱まる。w1）
                    const float coverage = edgeWidth > 0.0f ? std::clamp((radius - std::sqrt(dx * dx + dz * dz)) / std::min(edgeWidth, radius), 0.0f, 1.0f) : 1.0f;
                    // 負の量は乾かす（0 の下は乾いた分の所＝濡れ 0）。1 段（1 / kTerrainWetnessLevelsPerUnit）の半分より小さい量は、丸めで消える
                    const float next = std::clamp(wetness + amount * coverage, 0.0f, 1.0f) + m_wetnessDryOffset;
                    const auto level = static_cast<std::uint8_t>(std::clamp(std::round(next * kTerrainWetnessLevelsPerUnit), 0.0f, 255.0f));
                    if (level != texel.m_r) {
                        texel.m_r = level;
                        hasChanged = true;
                    }
                }
                written[static_cast<std::size_t>(z) * area.m_width + x] = texel;
            }
        }
        if (hasChanged) {
            (void)map.Write(area, written);
        }
    }

    void TerrainComponent::MarkWaterEdgeWetness() {
        if (m_field == nullptr || m_surfaceMaps == nullptr || !m_surfaceMaps->IsCreated()) {
            return;
        }
        const WetnessSystem& system = GetScene().GetWetness();
        const Vector3 origin = GetOrigin();
        const float cellSize = m_field->GetCellSize();
        const std::uint32_t width = m_surfaceMaps->GetWidth();
        const std::uint32_t height = m_surfaceMaps->GetHeight();
        TerrainTexelMap& map = m_surfaceMaps->GetWetnessMap();
        std::vector<TerrainTexel> texels(map.GetTexels().begin(), map.GetTexels().end());
        const auto full = static_cast<std::uint8_t>(std::clamp(std::round((1.0f + m_wetnessDryOffset) * kTerrainWetnessLevelsPerUnit), 0.0f, 255.0f));
        const float rewetLevel = (kWaterEdgeRewetBelow + m_wetnessDryOffset) * kTerrainWetnessLevelsPerUnit;
        // 書き直した枡を囲む四角だけを写す（濡れきった水辺は、乾いて kWaterEdgeRewetBelow を下回るまで書き直さない）
        std::uint32_t minX = width;
        std::uint32_t minZ = height;
        std::uint32_t maxX = 0;
        std::uint32_t maxZ = 0;
        for (std::uint32_t z = 0; z < height; ++z) {
            for (std::uint32_t x = 0; x < width; ++x) {
                const float localX = (static_cast<float>(x) + 0.5f) * cellSize;
                const float localZ = (static_cast<float>(z) + 0.5f) * cellSize;
                const std::optional<float> ground = m_field->TryGetHeight(localX, localZ);
                if (!ground) {
                    continue;
                }
                const Vector3 world = origin + Vector3(localX, *ground, localZ);
                const std::optional<float> water = system.FindWaterHeight(world);
                TerrainTexel& texel = texels[static_cast<std::size_t>(z) * width + x];
                if (water && world.y < *water + kWaterEdgeWetHeight && static_cast<float>(texel.m_r) < rewetLevel) {
                    texel.m_r = full;
                    minX = std::min(minX, x);
                    minZ = std::min(minZ, z);
                    maxX = std::max(maxX, x);
                    maxZ = std::max(maxZ, z);
                }
            }
        }
        if (minX <= maxX && minZ <= maxZ) {
            const TerrainTexelRect rect{ minX, minZ, maxX - minX + 1, maxZ - minZ + 1 };
            std::vector<TerrainTexel> written;
            written.reserve(static_cast<std::size_t>(rect.m_width) * rect.m_height);
            for (std::uint32_t z = rect.m_y; z < rect.m_y + rect.m_height; ++z) {
                const auto rowStart = texels.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(z) * width + rect.m_x);
                written.insert(written.end(), rowStart, rowStart + rect.m_width);
            }
            (void)map.Write(rect, written);
        }
    }

    void TerrainComponent::RebaseWetnessMap() {
        TerrainTexelMap& map = m_surfaceMaps->GetWetnessMap();
        std::vector<TerrainTexel> texels(map.GetTexels().begin(), map.GetTexels().end());
        const auto unit = static_cast<std::uint8_t>(kTerrainWetnessLevelsPerUnit);
        bool hasChanged = false;
        for (TerrainTexel& texel : texels) {
            if (texel.m_r > 0) {
                texel.m_r = texel.m_r > unit ? static_cast<std::uint8_t>(texel.m_r - unit) : std::uint8_t{ 0 };
                hasChanged = true;
            }
        }
        m_wetnessDryOffset = std::max(m_wetnessDryOffset - 1.0f, 0.0f);
        if (hasChanged) {
            (void)map.Write(TerrainTexelRect{ 0, 0, m_surfaceMaps->GetWidth(), m_surfaceMaps->GetHeight() }, texels);
        }
    }

    std::array<TerrainLayerGpuValues, kTerrainMaxLayerCount> TerrainComponent::MakeLayerGpuValues() const {
        std::array<TerrainLayerGpuValues, kTerrainMaxLayerCount> values{};
        for (std::size_t index = 0; index < m_layers.size(); ++index) {
            values[index] = MakeTerrainLayerGpuValues(m_layers[index]);
        }
        return values;
    }

    void TerrainComponent::RefreshLayerBufferContents() const {
        if (m_layerBuffer == nullptr) {
            return; // バッファが無い（層が無い、作れなかった、OnStart の前）。作るのは SyncLayerBuffer
        }
        // 層の絵を読み直すと、絵の SRV の枡の番号が変わり、前の枡は次のフレームに手放される。Debug の停止と一時停止の間は LateUpdate が呼ばれないので、
        // 描くフレームごとに、ここでも GPU の値を作り直して、渡した中身と比べる（違えば、中身を写し直す。頼みは、同じフレームの前の束で写る）。
        // 再生の間は、LateUpdate の SyncLayerBuffer が先に直すので、ここでは写らない
        const std::array<TerrainLayerGpuValues, kTerrainMaxLayerCount> values = MakeLayerGpuValues();
        if (std::memcmp(values.data(), m_layerGpuValues.data(), sizeof(values)) == 0) {
            return;
        }
        if (GetServices().GetGpuCompute().Upload(m_layerBuffer, std::as_bytes(std::span<const TerrainLayerGpuValues>(values)))) {
            m_layerGpuValues = values;
            m_gpuLayerCount = static_cast<std::uint32_t>(m_layers.size());
        }
    }

    void TerrainComponent::SyncLayerBuffer() {
        if (m_layers.empty()) {
            m_layerBuffer.reset(); // 層を外した（バッファは遅延解放の列へ渡る。前のフレームの描画が使い終わってから手放される）
            m_hasLayerBufferFailed = false;
            m_gpuLayerCount = 0;
            return;
        }
        // 毎回作って、前に渡した中身と比べる（層を変えたときと、層の絵を読み直して枡の番号が変わったときに、中身が変わる）
        const std::array<TerrainLayerGpuValues, kTerrainMaxLayerCount> values = MakeLayerGpuValues();
        const bool isSame = std::memcmp(values.data(), m_layerGpuValues.data(), sizeof(values)) == 0;
        if (isSame && (m_layerBuffer != nullptr || m_hasLayerBufferFailed)) {
            return; // 渡してある。作れなかった層は、中身が次に変わるまで作り直さない
        }
        GpuCompute& compute = GetServices().GetGpuCompute();
        if (compute.GetUploadBudgetBytes() == 0) {
            return; // 計算の口が初期化されていない（device の無い試し）。渡す先が無い
        }
        const std::span<const std::byte> bytes = std::as_bytes(std::span<const TerrainLayerGpuValues>(values));
        if (m_layerBuffer != nullptr) {
            // 中身だけを写す（計算の口の頼みに乗る。前の束で写る）。断られたら（頼みか予算がいっぱい。Warn は計算の口が出す）、次の LateUpdate にもう 1 回試す
            // （渡せた層の数も進めない。Material の自由欄には、GPU のバッファの中身と合う数だけを書く）
            if (compute.Upload(m_layerBuffer, bytes)) {
                m_layerGpuValues = values;
                m_gpuLayerCount = static_cast<std::uint32_t>(m_layers.size());
            }
            return;
        }
        GpuBufferDesc desc;
        desc.m_kind = GpuBufferKind::Structured;
        desc.m_elementSize = sizeof(TerrainLayerGpuValues);
        desc.m_elementCount = kTerrainMaxLayerCount;
        desc.m_name = L"TerrainLayers";
        m_layerBuffer = compute.CreateBuffer(desc, bytes);
        m_hasLayerBufferFailed = m_layerBuffer == nullptr; // Error は GpuBuffer が出す
        m_layerGpuValues = values;
        m_gpuLayerCount = m_layerBuffer != nullptr ? static_cast<std::uint32_t>(m_layers.size()) : 0;
    }

    void TerrainComponent::SyncSurface() {
        SyncLayerBuffer();
        if (m_material == nullptr) {
            return;
        }
        if (m_surfaceMaps == nullptr || !m_surfaceMaps->HasTextures()) {
            // 絵の GPU の側が無い: 層も重ね表示も描けない。前に書いた値があれば手放し、0 で描く（Material の PBR の欄で描く）。書いたことのない Material の自由欄には触らない
            ClearCustomParameters();
            return;
        }
        TerrainSurfaceParameters parameters;
        parameters.m_weightMapSrvIndices = { m_surfaceMaps->GetWeightMapSrvIndex(0), m_surfaceMaps->GetWeightMapSrvIndex(1) };
        parameters.m_overlaySrvIndex = m_surfaceMaps->GetOverlayMapSrvIndex();
        if (m_layerBuffer != nullptr) {
            // 層の数は、GPU のバッファに渡せた数（写しが断られている間は、前の数のまま。バッファの中身と合わない数で描かない）
            parameters.m_layerBufferSrvIndex = m_layerBuffer->GetSrvIndex();
            parameters.m_layerCount = m_gpuLayerCount;
        }
        parameters.m_overlayStrength = m_overlayStrength;
        parameters.m_detailDistance = m_layerDetailDistance;
        parameters.m_wetness = std::max(m_wetness, m_rainWetness);
        parameters.m_wetnessMapSrvIndex = m_surfaceMaps->GetWetnessMapSrvIndex();
        parameters.m_wetnessDryOffset = m_wetnessDryOffset;
        parameters.m_snow = m_snow;
        parameters.m_colorVariation = m_colorVariation;
        parameters.m_colorVariationSize = m_colorVariationSize;
        parameters.m_grain = m_grain;
        parameters.m_grainSize = m_grainSize;
        const std::array<Vector4, kMaterialCustomParameterCount> custom = MakeTerrainCustomParameters(parameters);
        for (std::size_t index = 0; index < custom.size(); ++index) {
            m_materialWriter.Write(index, custom[index]);
        }
        m_hasCustomParameters = true;
    }

    void TerrainComponent::SetWalkableLayer(std::shared_ptr<const TerrainValueLayer> layer) {
        if (layer == nullptr) {
            m_walkableLayer.reset();
            return;
        }
        const bool isMatched = m_field != nullptr && layer->GetSampleCountX() == m_field->GetSampleCountX() && layer->GetSampleCountZ() == m_field->GetSampleCountZ() &&
                               layer->GetCellSize() == m_field->GetCellSize();
        if (!isMatched) {
            ENGINE_LOG_ERROR(std::format("failed: terrain walkable layer ({} x {} samples, cell size {}) does not match the height field ({}); the layer was cleared.",
                layer->GetSampleCountX(), layer->GetSampleCountZ(), layer->GetCellSize(),
                m_field != nullptr ? std::format("{} x {} samples, cell size {}", m_field->GetSampleCountX(), m_field->GetSampleCountZ(), m_field->GetCellSize())
                                   : std::string("no terrain")));
            m_walkableLayer.reset();
            return;
        }
        m_walkableLayer = std::move(layer);
    }

    void TerrainComponent::SetChunkMaxLods(std::vector<std::uint8_t> maxLods) {
        if (!maxLods.empty() && maxLods.size() != m_chunkLods.size()) {
            ENGINE_LOG_ERROR(std::format("failed: terrain chunk max LOD count {} does not match the chunk count {}; the limits were cleared.", maxLods.size(),
                m_chunkLods.size()));
            m_chunkMaxLods.clear();
            return;
        }
        for (std::uint8_t& maxLod : maxLods) {
            maxLod = std::min<std::uint8_t>(maxLod, static_cast<std::uint8_t>(kTerrainLodCount - 1));
        }
        m_chunkMaxLods = std::move(maxLods);
    }

    void TerrainComponent::SetLodDistances(const std::array<float, kTerrainLodCount - 1>& distances) {
        const bool isValid = AreValidLodDistances(distances);
        ENGINE_ASSERT(isValid, "Terrain LOD distances must be finite, 0 or more, and in ascending order.");
        if (isValid) {
            m_lodDistances = distances;
        }
    }

    Vector3 TerrainComponent::GetOrigin() const { return GetTransform().GetWorldPosition(); }

    std::optional<float> TerrainComponent::TryGetHeight(const Vector3& worldPosition) const {
        if (m_field == nullptr) {
            return std::nullopt;
        }
        const Vector3 origin = GetOrigin();
        const std::optional<float> height = m_field->TryGetHeight(worldPosition.x - origin.x, worldPosition.z - origin.z);
        if (!height) {
            return std::nullopt;
        }
        return *height + origin.y;
    }

    std::optional<Vector3> TerrainComponent::TryGetNormal(const Vector3& worldPosition) const {
        if (m_field == nullptr) {
            return std::nullopt;
        }
        const Vector3 origin = GetOrigin();
        return m_field->TryGetNormal(worldPosition.x - origin.x, worldPosition.z - origin.z);
    }

    std::optional<TerrainRayHit> TerrainComponent::TryRaycast(const Ray& worldRay, float maxDistance) const {
        if (m_field == nullptr || !worldRay.IsValid()) {
            return std::nullopt;
        }
        const Vector3 origin = GetOrigin();
        std::optional<TerrainRayHit> hit = m_field->TryRaycast(Ray(worldRay.GetOrigin() - origin, worldRay.GetDirection()), maxDistance);
        if (hit) {
            hit->m_point += origin;
        }
        return hit;
    }

    std::optional<float> TerrainComponent::TryGetWalkability(const Vector3& worldPosition) const {
        if (m_field == nullptr || m_walkableLayer == nullptr) {
            return std::nullopt;
        }
        const Vector3 origin = GetOrigin();
        return m_walkableLayer->TryGetValue(worldPosition.x - origin.x, worldPosition.z - origin.z);
    }

    std::uint32_t TerrainComponent::GetChunkLod(std::uint32_t chunkIndex) const {
        const bool isInside = chunkIndex < m_chunkLods.size();
        ENGINE_ASSERT(isInside, "Terrain chunk index is out of range (or no terrain is set).");
        return isInside ? m_chunkLods[chunkIndex] : 0;
    }

    void TerrainComponent::LateUpdate(float deltaTime) {
        UpdateWetness(deltaTime);
        SyncSurface();
        if (m_field == nullptr || m_meshes == nullptr) {
            return;
        }
        // 描くカメラ（動いているもののうち、優先度が最大のもの。同じなら先に登録されたもの。Scene::CollectRender と同じ選び方）。
        // Component の外からは OnStart が済んだかが見えないので、IsActiveAndEnabled で見る（このフレームに有効にされて OnStart の前の
        // カメラを、1 フレームだけ描くカメラと取り違えることがある。そのフレームの段がずれるだけ）
        const CameraComponent* camera = nullptr;
        for (const CameraComponent* candidate : std::as_const(GetScene()).GetComponents<CameraComponent>()) {
            if (candidate->IsActiveAndEnabled() && (camera == nullptr || candidate->GetPriority() > camera->GetPriority())) {
                camera = candidate;
            }
        }
        if (camera == nullptr) {
            std::fill(m_chunkLods.begin(), m_chunkLods.end(), std::uint8_t{ 0 });
            return;
        }
        const Vector3 cameraInTerrain = camera->GetTransform().GetWorldPosition() - GetOrigin();
        // LOD の品質の偏り（小さいほど早く粗い段。LodGroup の画面の大きさに掛けるのと同じ向きになるように、段を下げる距離に掛ける。置いた距離は変えない）
        std::array<float, kTerrainLodCount - 1> scaledDistances = m_lodDistances;
        const float lodBias = GetServices().GetQualitySettings().m_lodBias;
        for (float& distance : scaledDistances) {
            distance *= lodBias;
        }
        for (std::size_t chunk = 0; chunk < m_chunkLods.size(); ++chunk) {
            const float distance = ComputeTerrainChunkDistance(m_meshes->m_bounds[chunk], cameraInTerrain);
            const auto lod = static_cast<std::uint8_t>(SelectTerrainChunkLod(distance, scaledDistances));
            // 段の上限のある塊（川の溝など）は、それより粗くしない
            m_chunkLods[chunk] = m_chunkMaxLods.empty() ? lod : std::min(lod, m_chunkMaxLods[chunk]);
        }
    }

    void TerrainComponent::Submit(RenderQueue& queue) const {
        if (m_field == nullptr || m_meshes == nullptr || m_material == nullptr) {
            return;
        }
        // 層のバッファの中身（層の絵の枡の番号を含む）が古ければ、描く前に写し直す（Debug の停止の間は LateUpdate が呼ばれない）
        RefreshLayerBufferContents();
        RenderItem item;
        item.m_material = m_material.get();
        item.m_world = Matrix::Translation(GetOrigin()); // 回転と拡大縮小は使わない（問い合わせと同じ空間）
        item.m_subMeshIndex = 0;
        item.m_shouldCastShadows = m_isShadowCastingEnabled;
        item.m_shouldReceiveShadows = m_isShadowReceivingEnabled;
        // 「物ごと」の色分けの番号（Game と Scene の窓の「表示」の「色分け: 物ごと」。MeshRenderer と同じ作り方。どの塊も、この地形の番号）
        item.SetDebugColorKey(kObjectDebugColorKeySlot, static_cast<std::uint8_t>((reinterpret_cast<std::uintptr_t>(this) >> 4u) % 251u));
#if ENGINE_DEBUG_TOOLS
        // 持ち主（Debug の Scene の窓のクリックで選ぶ口と、選んだ物の縁。EditorPickPass が読む）。どの塊も、この地形の GameObject を指す
        item.m_pickOwner = GetGameObject().GetHandle().ToEditorPickOwner();
#endif
        for (std::size_t chunk = 0; chunk < m_meshes->m_meshes.size(); ++chunk) {
            const std::uint32_t lod = chunk < m_chunkLods.size() ? m_chunkLods[chunk] : 0;
            const Mesh* mesh = m_meshes->m_meshes[chunk][lod].get();
            if (mesh == nullptr) {
                continue;
            }
            item.m_mesh = mesh;
            // 「LOD の段」の色分けの番号（「表示」の「色分け: LOD の段」。塊ごとに、今の段。0 が一番細かい）
            item.SetDebugColorKey(kLodDebugColorKeySlot, static_cast<std::uint8_t>(lod));
            queue.Submit(item);
        }
        // 層の重みと重ね表示の絵に、まだ GPU へ写していない所があれば、このフレームに写す物として積む（RenderSystem::Draw が、前の束で、塊を描く前に写す）
        if (m_surfaceMaps != nullptr && m_surfaceMaps->HasPendingUploads()) {
            queue.SubmitTerrainSurfaceMaps(*m_surfaceMaps);
        }
    }

    void TerrainComponent::Describe(TypeBuilder<TerrainComponent>& t) {
        // 表面の値は、直したらすぐ Material の自由欄に書く（Debug の停止の間は LateUpdate が呼ばれない）。まだ書いていない（OnStart の前か、絵が無い）なら、次の SyncSurface を待つ
        const auto syncSurface = [](TerrainComponent& terrain) {
            if (terrain.m_hasCustomParameters) {
                terrain.SyncSurface();
            }
        };
        ENGINE_PROPERTY(t, "overlayStrength", GetOverlayStrength, SetOverlayStrength)
            .Label("重ね表示の濃さ", "Overlay strength").Speed(kUnitValueDragSpeed).Range(0.0, 1.0).OnChanged(syncSurface);
        ENGINE_PROPERTY(t, "layerDetailDistance", GetLayerDetailDistance, SetLayerDetailDistance)
            .Label("層を細かく貼る距離", "Layer detail distance").Speed(kLodDistanceDragSpeed).Min(0.0).DragRange(0.0, kMaxLodDistanceDrag).OnChanged(syncSurface);
        ENGINE_PROPERTY(t, "wetness", GetWetness, SetWetness).Label("濡れ", "Wetness").Speed(kUnitValueDragSpeed).Range(0.0, 1.0).OnChanged(syncSurface);
        ENGINE_PROPERTY(t, "snow", GetSnow, SetSnow).Label("雪", "Snow").Speed(kUnitValueDragSpeed).Range(0.0, 1.0).OnChanged(syncSurface);
        // 遠景の色むらと近景の粒（9e2n の続きの R3）
        ENGINE_PROPERTY(t, "colorVariation", GetColorVariation, SetColorVariation).Label("遠景の色むら", "Color variation").Speed(kUnitValueDragSpeed).Range(0.0, 1.0).OnChanged(syncSurface);
        ENGINE_PROPERTY(t, "colorVariationSize", GetColorVariationSize, SetColorVariationSize)
            .Label("色むらの大きさ", "Color variation size")
            .Speed(kUnitValueDragSpeed)
            .MinExclusive(0.0)
            .DragRange(1.0, 100.0)
            .OnChanged(syncSurface);
        ENGINE_PROPERTY(t, "grain", GetGrain, SetGrain).Label("近景の粒", "Grain").Speed(kUnitValueDragSpeed).Range(0.0, 1.0).OnChanged(syncSurface);
        ENGINE_PROPERTY(t, "grainSize", GetGrainSize, SetGrainSize).Label("粒の大きさ", "Grain size").Speed(kUnitValueDragSpeed).MinExclusive(0.0).DragRange(0.02, 2.0).OnChanged(syncSurface);
        // 段を下げる距離（次のフレームの LateUpdate から効く。コードとしてコピーは 3 つを 1 行の SetLodDistances にする）
        static_assert(kTerrainLodCount - 1 == 3, "the LOD distance fields assume 3 distances.");
        constexpr const char* kLodDistanceCode = "SetLodDistances({ {lod1Distance}, {lod2Distance}, {lod3Distance} })";
        t.Property("lod1Distance", [](const TerrainComponent& terrain) { return terrain.m_lodDistances[0]; },
             [](TerrainComponent& terrain, float distance) { terrain.SetLodDistances(PushLodDistance(terrain.m_lodDistances, 0, distance)); })
            .Label("段 1 の距離", "LOD 1 distance").Speed(kLodDistanceDragSpeed).Min(0.0).DragRange(0.0, kMaxLodDistanceDrag).Code(kLodDistanceCode);
        t.Property("lod2Distance", [](const TerrainComponent& terrain) { return terrain.m_lodDistances[1]; },
             [](TerrainComponent& terrain, float distance) { terrain.SetLodDistances(PushLodDistance(terrain.m_lodDistances, 1, distance)); })
            .Label("段 2 の距離", "LOD 2 distance").Speed(kLodDistanceDragSpeed).Min(0.0).DragRange(0.0, kMaxLodDistanceDrag).Code(kLodDistanceCode);
        t.Property("lod3Distance", [](const TerrainComponent& terrain) { return terrain.m_lodDistances[2]; },
             [](TerrainComponent& terrain, float distance) { terrain.SetLodDistances(PushLodDistance(terrain.m_lodDistances, 2, distance)); })
            .Label("段 3 の距離", "LOD 3 distance").Speed(kLodDistanceDragSpeed).Min(0.0).DragRange(0.0, kMaxLodDistanceDrag).Code(kLodDistanceCode);
        // 影の印（次のフレームの描画から効く）
        ENGINE_PROPERTY(t, "castShadows", IsShadowCastingEnabled, SetShadowCastingEnabled).Label("影を落とす", "Cast shadows");
        ENGINE_PROPERTY(t, "receiveShadows", IsShadowReceivingEnabled, SetShadowReceivingEnabled).Label("影を受ける", "Receive shadows");
    }

#if ENGINE_DEBUG_TOOLS
    void TerrainComponent::OnDebugGui(IDebugGui& gui) {
        const DebugLanguage language = gui.GetLanguage();
        if (m_field == nullptr || m_meshes == nullptr) {
            gui.ShowText(SelectDebugText(language, "(地形なし)", "(no terrain)"));
            return;
        }
        // ラベルは ID を兼ねるので、日本語の側は "<日本語>###<英語>" と書く（FW12-DBG-002）
        gui.ShowValue(SelectDebugText(language, "塊の数###Chunks", "Chunks"), static_cast<int>(m_meshes->GetChunkCount()));
        std::array<int, kTerrainLodCount> counts{};
        for (const std::uint8_t lod : m_chunkLods) {
            ++counts[std::min<std::size_t>(lod, kTerrainLodCount - 1)];
        }
        const std::array<const char*, kTerrainLodCount> labels = { SelectDebugText(language, "段 0 の塊###LOD 0 chunks", "LOD 0 chunks"),
            SelectDebugText(language, "段 1 の塊###LOD 1 chunks", "LOD 1 chunks"), SelectDebugText(language, "段 2 の塊###LOD 2 chunks", "LOD 2 chunks"),
            SelectDebugText(language, "段 3 の塊###LOD 3 chunks", "LOD 3 chunks") };
        for (std::size_t lod = 0; lod < kTerrainLodCount; ++lod) {
            gui.ShowValue(labels[lod], counts[lod]);
        }
        // 段の上限で、一番粗い段まで下がらない塊の数（SetChunkMaxLods。川の溝のある塊など）
        const auto limitedCount = std::count_if(m_chunkMaxLods.begin(), m_chunkMaxLods.end(),
            [](std::uint8_t maxLod) { return maxLod < static_cast<std::uint8_t>(kTerrainLodCount - 1); });
        gui.ShowValue(SelectDebugText(language, "段の上限のある塊###LOD-limited chunks", "LOD-limited chunks"), static_cast<int>(limitedCount));
        // 歩ける範囲の層（SetWalkableLayer）を置いてあるか
        gui.ShowText(m_walkableLayer != nullptr ? SelectDebugText(language, "歩ける範囲の層: あり", "Walkable layer: set")
                                                : SelectDebugText(language, "歩ける範囲の層: なし", "Walkable layer: none"));
        // 層（層の数、GPU に届いているか。重ね表示の濃さなどの直せる値は、欄の表が出す）
        gui.ShowValue(SelectDebugText(language, "層の数###Layers", "Layers"), static_cast<int>(m_layers.size()));
        gui.ShowText(HasGpuLayers() ? SelectDebugText(language, "層: GPU に届いている", "Layers: on the GPU")
                                    : SelectDebugText(language, "層: 描いていない（Material の PBR の欄で描く）", "Layers: not drawn (the material's PBR values are used)"));
    }
#endif
    ENGINE_REGISTER_COMPONENT(TerrainComponent, "Rendering");
} // namespace Engine
