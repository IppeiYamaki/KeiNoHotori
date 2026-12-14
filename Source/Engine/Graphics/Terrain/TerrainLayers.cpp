#include "Engine/Graphics/Terrain/TerrainLayers.h"

#include <algorithm>
#include <cmath>

#include "Engine/Graphics/Texture.h"
#include "Engine/Utility/Math/ColorSpace.h"

namespace Engine {
    namespace {
        /// @brief value を [low, high] に収める（NaN と無限は fallback にする）。
        [[nodiscard]] float ClampFinite(float value, float low, float high, float fallback) { return std::isfinite(value) ? std::clamp(value, low, high) : fallback; }

        /// @brief 作られている絵なら、SRV の枡の番号を outIndex に書いて true（そうでなければ、outIndex は変えずに false）。
        [[nodiscard]] bool TryGetSrvIndex(const std::shared_ptr<Texture>& texture, std::uint32_t& outIndex) {
            if (texture == nullptr || !texture->IsCreated()) {
                return false;
            }
            outIndex = texture->GetSrvIndex();
            return true;
        }
    } // namespace

    TerrainLayerGpuValues MakeTerrainLayerGpuValues(const TerrainLayerDesc& layer) {
        const TerrainLayerDesc defaults;
        TerrainLayerGpuValues values;
        // 色は見た目の色で受け、GPU に渡す所で線形に直す（FW12-COL-001）
        const Vector3 baseColor = ToShaderColor(Vector3(ClampFinite(layer.m_baseColor.x, 0.0f, 1.0f, defaults.m_baseColor.x), ClampFinite(layer.m_baseColor.y, 0.0f, 1.0f, defaults.m_baseColor.y),
            ClampFinite(layer.m_baseColor.z, 0.0f, 1.0f, defaults.m_baseColor.z)));
        values.m_baseColor = { baseColor.x, baseColor.y, baseColor.z };
        values.m_uvScale = 1.0f / ClampFinite(layer.m_tileSize, kTerrainMinLayerTileSize, kTerrainMaxLayerTileSize, defaults.m_tileSize);
        if (TryGetSrvIndex(layer.m_baseColorTexture, values.m_baseColorTextureIndex)) {
            values.m_flags |= kTerrainLayerFlagBaseColorTexture;
        }
        if (TryGetSrvIndex(layer.m_normalTexture, values.m_normalTextureIndex)) {
            values.m_flags |= kTerrainLayerFlagNormalTexture;
        }
        if (TryGetSrvIndex(layer.m_surfaceTexture, values.m_surfaceTextureIndex)) {
            values.m_flags |= kTerrainLayerFlagSurfaceTexture;
        }
        if (layer.m_isTriplanar) {
            values.m_flags |= kTerrainLayerFlagTriplanar;
        }
        values.m_normalScale = ClampFinite(layer.m_normalStrength, 0.0f, kTerrainMaxLayerNormalStrength, defaults.m_normalStrength);
        values.m_roughness = ClampFinite(layer.m_roughness, 0.0f, 1.0f, defaults.m_roughness);
        values.m_metallic = ClampFinite(layer.m_metallic, 0.0f, 1.0f, defaults.m_metallic);
        values.m_heightBlend = ClampFinite(layer.m_heightBlend, 0.0f, 1.0f, defaults.m_heightBlend);
        return values;
    }

    std::array<Vector4, kMaterialCustomParameterCount> MakeTerrainCustomParameters(const TerrainSurfaceParameters& parameters) {
        static_assert(kMaterialCustomParameterCount >= 4, "the terrain uses four custom parameters.");
        std::array<Vector4, kMaterialCustomParameterCount> custom{};
        custom[0] = Vector4(static_cast<float>(parameters.m_layerBufferSrvIndex), static_cast<float>(parameters.m_weightMapSrvIndices[0]), static_cast<float>(parameters.m_weightMapSrvIndices[1]),
            static_cast<float>(parameters.m_overlaySrvIndex));
        const std::uint32_t layerCount = std::min(parameters.m_layerCount, kTerrainMaxLayerCount);
        const float detailDistance = std::isfinite(parameters.m_detailDistance) ? std::max(parameters.m_detailDistance, 0.0f) : 0.0f;
        custom[1] = Vector4(static_cast<float>(layerCount), ClampFinite(parameters.m_overlayStrength, 0.0f, 1.0f, 0.0f), detailDistance,
            static_cast<float>(parameters.m_wetnessMapSrvIndex));
        custom[2] = Vector4(ClampFinite(parameters.m_wetness, 0.0f, 1.0f, 0.0f), ClampFinite(parameters.m_snow, 0.0f, 1.0f, 0.0f),
            ClampFinite(parameters.m_colorVariation, 0.0f, 1.0f, 0.0f), ClampFinite(parameters.m_grain, 0.0f, 1.0f, 0.0f));
        // 遠景の色むらと近景の粒の大きさ（9e2n の続きの R3）
        const auto toSize = [](float size) { return std::isfinite(size) ? std::max(size, 0.0f) : 0.0f; };
        custom[3] = Vector4(toSize(parameters.m_colorVariationSize), toSize(parameters.m_grainSize), ClampFinite(parameters.m_wetnessDryOffset, 0.0f, 1.0f, 0.0f), 0.0f);
        return custom;
    }
} // namespace Engine
