#include "Engine/Graphics/Terrain/TerrainSurfaceMaps.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <span>
#include <utility>

#include <d3d12.h>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/TextureData.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    // CPU の段（TerrainTexelMap.h）の境界は、D3D12 の決まりと同じ（写す四角の量の見積もりが、Texture::WriteRgba8Region の切り出す量と合う）
    static_assert(kTerrainTexelUploadRowAlignment == D3D12_TEXTURE_DATA_PITCH_ALIGNMENT && kTerrainTexelUploadPlacementAlignment == D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT,
        "the terrain texel upload alignments must match D3D12.");

    namespace {
        /// @brief 重ね表示の絵の番号（重みの絵の次）。
        constexpr std::size_t kOverlayMapIndex = kTerrainWeightMapCount;

        /// @brief 濡れの絵の番号（重ね表示の次。濡れの仕組みの wt1）。
        constexpr std::size_t kWetnessMapIndex = kOverlayMapIndex + 1;

        /// @brief GPU の絵の名前（重み 0、重み 1、重ね表示、濡れの順）。
        constexpr std::array<const wchar_t*, TerrainSurfaceMaps::kMapCount> kTextureNames = { L"TerrainWeightMap0", L"TerrainWeightMap1", L"TerrainOverlayMap",
            L"TerrainWetnessMap" };

        /// @brief 絵の四角の範囲の画素を、行の間に隙間なく outBytes に並べる（1 画素 4 バイト。R、G、B、A の順）。
        void CopyRectTexels(const TerrainTexelMap& map, const TerrainTexelRect& rect, std::vector<std::uint8_t>& outBytes) {
            const std::span<const TerrainTexel> texels = map.GetTexels();
            const std::size_t rowBytes = static_cast<std::size_t>(rect.m_width) * sizeof(TerrainTexel);
            outBytes.resize(rowBytes * rect.m_height);
            for (std::uint32_t row = 0; row < rect.m_height; ++row) {
                const std::size_t first = static_cast<std::size_t>(rect.m_y + row) * map.GetWidth() + rect.m_x;
                std::memcpy(outBytes.data() + rowBytes * row, texels.data() + first, rowBytes);
            }
        }
    } // namespace

    TerrainSurfaceMaps::TerrainSurfaceMaps() = default;

    TerrainSurfaceMaps::~TerrainSurfaceMaps() { Destroy(); }

    bool TerrainSurfaceMaps::Create(std::uint32_t width, std::uint32_t height) {
        Destroy();
        std::vector<TerrainTexelMap> texelMaps;
        texelMaps.reserve(kMapCount);
        for (std::size_t index = 0; index < kMapCount; ++index) {
            // 重みの絵 0 は、全部を層 0 で塗る（何も塗っていない地形が、層 0 で出る）
            const TerrainTexel fill = index == 0 ? TerrainTexel{ 255, 0, 0, 0 } : TerrainTexel{};
            std::optional<TerrainTexelMap> texelMap = TerrainTexelMap::TryCreate(width, height, fill);
            if (!texelMap) {
                return false; // Error は TryCreate が出す（大きさが範囲の外。1 枚目で止まる）
            }
            texelMaps.push_back(std::move(*texelMap));
        }
        m_texelMaps = std::move(texelMaps);
        return true;
    }

    bool TerrainSurfaceMaps::Create(GraphicsDevice& device, std::uint32_t width, std::uint32_t height) {
        if (!Create(width, height)) {
            return false;
        }
        for (std::size_t index = 0; index < kMapCount; ++index) {
            // 重ね表示は色の絵（RGB が見た目の色。読むと線形の値）、重みと濡れはデータの絵
            const TextureColorSpace colorSpace = index == kOverlayMapIndex ? TextureColorSpace::Color : TextureColorSpace::Data;
            CopyRectTexels(m_texelMaps[index], TerrainTexelRect{ 0, 0, width, height }, m_uploadScratch);
            if (!m_textures[index].CreateWritableRgba8(device, width, height, m_uploadScratch, colorSpace, kTextureNames[index])) {
                Destroy(); // Error は Texture が出す
                return false;
            }
            // 初めの中身は写したので、変わった四角を空にする
            (void)m_texelMaps[index].TakeDirtyRects();
        }
        m_device = &device;
        return true;
    }

    void TerrainSurfaceMaps::Destroy() {
        for (Texture& texture : m_textures) {
            texture.Destroy();
        }
        m_texelMaps.clear();
        m_uploadScratch.clear();
        m_device = nullptr;
    }

    TerrainTexelMap& TerrainSurfaceMaps::GetWeightMap(std::uint32_t index) {
        ENGINE_ASSERT(IsCreated() && index < kTerrainWeightMapCount, "TerrainSurfaceMaps::GetWeightMap needs created maps and an index below kTerrainWeightMapCount.");
        return m_texelMaps[std::min(index, kTerrainWeightMapCount - 1)];
    }

    const TerrainTexelMap& TerrainSurfaceMaps::GetWeightMap(std::uint32_t index) const {
        ENGINE_ASSERT(IsCreated() && index < kTerrainWeightMapCount, "TerrainSurfaceMaps::GetWeightMap needs created maps and an index below kTerrainWeightMapCount.");
        return m_texelMaps[std::min(index, kTerrainWeightMapCount - 1)];
    }

    TerrainTexelMap& TerrainSurfaceMaps::GetOverlayMap() {
        ENGINE_ASSERT(IsCreated(), "TerrainSurfaceMaps::GetOverlayMap needs created maps.");
        return m_texelMaps[kOverlayMapIndex];
    }

    const TerrainTexelMap& TerrainSurfaceMaps::GetOverlayMap() const {
        ENGINE_ASSERT(IsCreated(), "TerrainSurfaceMaps::GetOverlayMap needs created maps.");
        return m_texelMaps[kOverlayMapIndex];
    }

    std::uint32_t TerrainSurfaceMaps::GetWeightMapSrvIndex(std::uint32_t index) const {
        ENGINE_ASSERT(index < kTerrainWeightMapCount, "TerrainSurfaceMaps::GetWeightMapSrvIndex needs an index below kTerrainWeightMapCount.");
        return m_textures[std::min(index, kTerrainWeightMapCount - 1)].GetSrvIndex();
    }

    std::uint32_t TerrainSurfaceMaps::GetOverlayMapSrvIndex() const { return m_textures[kOverlayMapIndex].GetSrvIndex(); }

    TerrainTexelMap& TerrainSurfaceMaps::GetWetnessMap() {
        ENGINE_ASSERT(IsCreated(), "TerrainSurfaceMaps::GetWetnessMap needs created maps.");
        return m_texelMaps[kWetnessMapIndex];
    }

    const TerrainTexelMap& TerrainSurfaceMaps::GetWetnessMap() const {
        ENGINE_ASSERT(IsCreated(), "TerrainSurfaceMaps::GetWetnessMap needs created maps.");
        return m_texelMaps[kWetnessMapIndex];
    }

    std::uint32_t TerrainSurfaceMaps::GetWetnessMapSrvIndex() const { return m_textures[kWetnessMapIndex].GetSrvIndex(); }

    bool TerrainSurfaceMaps::HasPendingUploads() const {
        return m_device != nullptr && std::any_of(m_texelMaps.begin(), m_texelMaps.end(), [](const TerrainTexelMap& texelMap) { return texelMap.HasDirtyRects(); });
    }

    std::uint64_t TerrainSurfaceMaps::Upload(std::uint64_t budgetBytes) {
        if (!HasPendingUploads()) {
            return 0;
        }
        ENGINE_ASSERT(m_device->IsFrameOpen(), "TerrainSurfaceMaps::Upload must be called inside a frame.");
        if (!m_device->IsFrameOpen()) {
            return 0; // フレームの外で書くと、写し終わるまで GPU を待つ。変わった四角は残して、次の描くフレームに写す
        }
        std::uint64_t uploadedBytes = 0;
        bool isRingFull = false;
        for (std::size_t index = 0; index < kMapCount; ++index) {
            TerrainTexelMap& texelMap = m_texelMaps[index];
            if (!texelMap.HasDirtyRects()) {
                continue;
            }
            const std::vector<TerrainTexelRect> dirtyRects = texelMap.TakeDirtyRects();
            const TerrainTexelUploadPlan plan = PlanTerrainTexelUploads(dirtyRects, isRingFull ? 0 : budgetBytes - uploadedBytes);
            for (const TerrainTexelRect& rect : plan.m_uploads) {
                if (!isRingFull) {
                    CopyRectTexels(texelMap, rect, m_uploadScratch);
                    isRingFull = !m_textures[index].WriteRgba8Region(*m_device, rect.m_x, rect.m_y, rect.m_width, rect.m_height, m_uploadScratch);
                }
                if (isRingFull) {
                    (void)texelMap.MarkDirty(rect); // リングから切り出せなかった（Error はリングが出す）。この後の四角も含めて、次のフレームに回す
                }
                else {
                    uploadedBytes += ComputeTerrainTexelUploadBytes(rect);
                }
            }
            for (const TerrainTexelRect& rect : plan.m_deferred) {
                (void)texelMap.MarkDirty(rect);
            }
        }
        return uploadedBytes;
    }
} // namespace Engine
