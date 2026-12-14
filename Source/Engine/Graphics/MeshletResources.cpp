#include "Engine/Graphics/MeshletResources.h"

#include <array>
#include <cstddef>
#include <cstring>
#include <format>
#include <limits>
#include <optional>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/ResourceUploader.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief メッシュレットのバッファの中の、表ごとの境界（バイト。メッシュレットの表の 16 バイトと、生の SRV の 4 バイトの倍数）。
        constexpr std::uint64_t kSectionAlignment = 16;

        /// @brief 値を alignment（2 のべき）の倍数に切り上げる。
        [[nodiscard]] constexpr std::uint64_t AlignUp(std::uint64_t value, std::uint64_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }
    } // namespace

    bool MeshletResources::Create(GraphicsDevice& device, ResourceUploader& uploader, const MeshletSourceBuffers& sources, MeshletData data) {
        ENGINE_ASSERT(!IsCreated(), "MeshletResources::Create is called twice (Release first).");
        ENGINE_ASSERT(sources.m_vertexBuffer != nullptr && sources.m_outlineNormalBuffer != nullptr && sources.m_vertexCount > 0, "the mesh buffers must be created first.");
        ENGINE_ASSERT(uploader.IsOpen(), "MeshletResources::Create needs ResourceUploader::Begin first (Mesh::CreateBuffers opens it).");
        if (data.m_meshlets.empty()) {
            return true; // 三角形の無い Mesh（描く物が無い）。何も作らない（IsCreated は false のまま。OutlinePass は頂点シェーダーの道にする）
        }
        // 1 本のバッファに、表ごとに 16 の境界で並べる（頭の位置は MeshletCB に書くので 32 ビットに収める）
        const std::uint64_t meshletBytes = static_cast<std::uint64_t>(data.m_meshlets.size()) * sizeof(Meshlet);
        const std::uint64_t vertexIndexOffset = AlignUp(meshletBytes, kSectionAlignment);
        const std::uint64_t triangleOffset = AlignUp(vertexIndexOffset + static_cast<std::uint64_t>(data.m_vertexIndices.size()) * sizeof(std::uint32_t), kSectionAlignment);
        const std::uint64_t totalBytes = AlignUp(triangleOffset + static_cast<std::uint64_t>(data.m_triangles.size()) * sizeof(std::uint32_t), kSectionAlignment);
        if (totalBytes > std::numeric_limits<std::uint32_t>::max()) {
            ENGINE_LOG_ERROR(std::format("failed: the meshlet buffer is too large ({} bytes).", totalBytes));
            return false;
        }
        std::vector<std::byte> bytes(static_cast<std::size_t>(totalBytes));
        std::memcpy(bytes.data(), data.m_meshlets.data(), static_cast<std::size_t>(meshletBytes));
        std::memcpy(bytes.data() + vertexIndexOffset, data.m_vertexIndices.data(), data.m_vertexIndices.size() * sizeof(std::uint32_t));
        std::memcpy(bytes.data() + triangleOffset, data.m_triangles.data(), data.m_triangles.size() * sizeof(std::uint32_t));
        Microsoft::WRL::ComPtr<ID3D12Resource> buffer = uploader.CreateBufferWithData(bytes, L"MeshMeshletBuffer");
        if (!buffer) {
            return false; // Error は ResourceUploader が出す
        }

        // 枡（頂点、平均した法線、メッシュレットの 3 つは必ず。倍率と重みは、ある Mesh だけ）。どれか借りられなければ、借りた分を返して失敗
        GpuDescriptorHeap& heap = device.GetGpuDescriptorHeap();
        std::array<GpuDescriptor, 5> descriptors{};
        std::array<bool, 5> isNeeded = { true, sources.m_outlineScaleBuffer != nullptr, true, sources.m_skinWeightBuffer != nullptr, true };
        for (std::size_t i = 0; i < descriptors.size(); ++i) {
            if (!isNeeded[i]) {
                continue;
            }
            const std::optional<GpuDescriptor> descriptor = heap.TryAllocate();
            if (!descriptor) {
                for (const GpuDescriptor& allocated : descriptors) {
                    device.FreeDescriptorLater(allocated); // 空の枡は無視される
                }
                device.ReleaseLater(std::move(buffer));
                return false; // Error は GpuDescriptorHeap が出す
            }
            descriptors[i] = *descriptor;
        }
        ID3D12Device* const d3dDevice = device.GetDevice();
        const std::uint64_t vertexCount = sources.m_vertexCount;
        WriteByteAddressBufferSrv(d3dDevice, sources.m_vertexBuffer, vertexCount * sizeof(VertexPositionNormalTexture), descriptors[0]);
        if (isNeeded[1]) {
            WriteByteAddressBufferSrv(d3dDevice, sources.m_outlineScaleBuffer, vertexCount * sizeof(float), descriptors[1]);
        }
        WriteByteAddressBufferSrv(d3dDevice, sources.m_outlineNormalBuffer, vertexCount * sizeof(VertexOutlineNormal), descriptors[2]);
        if (isNeeded[3]) {
            WriteByteAddressBufferSrv(d3dDevice, sources.m_skinWeightBuffer, vertexCount * sizeof(VertexSkinWeights), descriptors[3]);
        }
        WriteByteAddressBufferSrv(d3dDevice, buffer.Get(), totalBytes, descriptors[4]);

        m_buffer = std::move(buffer);
        m_vertexBufferSrv = descriptors[0];
        m_outlineScaleSrv = descriptors[1];
        m_outlineNormalSrv = descriptors[2];
        m_skinWeightSrv = descriptors[3];
        m_tableSrv = descriptors[4];
        m_vertexIndexOffset = static_cast<std::uint32_t>(vertexIndexOffset);
        m_triangleOffset = static_cast<std::uint32_t>(triangleOffset);
        m_meshletCount = static_cast<std::uint32_t>(data.m_meshlets.size());
        m_subMeshRanges = std::move(data.m_subMeshRanges);
        return true;
    }

    void MeshletResources::Release(GraphicsDevice& device) {
        for (GpuDescriptor* descriptor : { &m_tableSrv, &m_skinWeightSrv, &m_outlineNormalSrv, &m_outlineScaleSrv, &m_vertexBufferSrv }) {
            device.FreeDescriptorLater(*descriptor); // 空の枡は無視される
            *descriptor = GpuDescriptor{};
        }
        device.ReleaseLater(std::move(m_buffer));
        m_buffer.Reset();
        m_vertexIndexOffset = 0;
        m_triangleOffset = 0;
        m_meshletCount = 0;
        m_subMeshRanges.clear();
    }
} // namespace Engine
