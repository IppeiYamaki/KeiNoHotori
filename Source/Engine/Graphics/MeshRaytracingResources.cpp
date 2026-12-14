#include "Engine/Graphics/MeshRaytracingResources.h"

#include <format>
#include <optional>

#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 値を alignment（2 のべき）の倍数に切り上げる。
        [[nodiscard]] constexpr std::uint64_t AlignUp(std::uint64_t value, std::uint64_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }

        /// @brief バッファの生の SRV（ByteAddressBuffer。R32_TYPELESS の 4 バイトずつ）を枡に書く。
        void WriteRawBufferSrv(ID3D12Device* device, ID3D12Resource* buffer, std::uint64_t byteSize, const GpuDescriptor& descriptor) {
            D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
            desc.Format = DXGI_FORMAT_R32_TYPELESS;
            desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc.Buffer.FirstElement = 0;
            desc.Buffer.NumElements = static_cast<UINT>(byteSize / 4);
            desc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
            device->CreateShaderResourceView(buffer, &desc, descriptor.m_cpu);
        }
    } // namespace

    Microsoft::WRL::ComPtr<ID3D12Resource> CreateRaytracingBuffer(ID3D12Device* device, std::uint64_t size, D3D12_RESOURCE_STATES initialState, const wchar_t* name) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = AlignUp(size, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
        const HRESULT result = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, initialState, nullptr, IID_PPV_ARGS(buffer.GetAddressOf()));
        TrackGpuMemory(buffer.Get(), GpuMemoryCategory::AccelerationStructure); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for a raytracing buffer ({} bytes, hr=0x{:08X}).", desc.Width, static_cast<unsigned int>(result)));
            return nullptr;
        }
        (void)buffer->SetName(name);
        return buffer;
    }

    bool MeshRaytracingResources::EnsureViews(GraphicsDevice& device, const Mesh& mesh) {
        if (HasViews()) {
            return true;
        }
        ID3D12Resource* const vertexBuffer = mesh.GetVertexBuffer();
        ID3D12Resource* const indexBuffer = mesh.GetIndexBuffer();
        if (vertexBuffer == nullptr || indexBuffer == nullptr) {
            ENGINE_LOG_ERROR("failed: the mesh's raytracing views cannot be created (the mesh is not created).");
            return false;
        }
        // 幾何はサブメッシュごとに 1 つ（インデックスの無いサブメッシュは飛ばす）
        std::vector<std::uint32_t> geometrySubMeshes;
        const std::span<const SubMesh> subMeshes = mesh.GetSubMeshes();
        for (std::uint32_t index = 0; index < subMeshes.size(); ++index) {
            if (subMeshes[index].m_indexCount != 0) {
                geometrySubMeshes.push_back(index);
            }
        }
        if (geometrySubMeshes.empty()) {
            ENGINE_LOG_ERROR("failed: the mesh has no triangles for an acceleration structure.");
            return false;
        }
        const std::optional<GpuDescriptor> vertexSrv = device.GetGpuDescriptorHeap().TryAllocate();
        const std::optional<GpuDescriptor> indexSrv = vertexSrv ? device.GetGpuDescriptorHeap().TryAllocate() : std::nullopt;
        if (!indexSrv) {
            if (vertexSrv) {
                device.FreeDescriptorLater(*vertexSrv);
            }
            return false; // Error は GpuDescriptorHeap が出す
        }
        WriteRawBufferSrv(device.GetDevice(), vertexBuffer, static_cast<std::uint64_t>(mesh.GetVertexCount()) * sizeof(VertexPositionNormalTexture), *vertexSrv);
        WriteRawBufferSrv(device.GetDevice(), indexBuffer, static_cast<std::uint64_t>(mesh.GetIndexCount()) * sizeof(std::uint32_t), *indexSrv);
        m_vertexBufferSrv = *vertexSrv;
        m_indexBufferSrv = *indexSrv;
        m_geometrySubMeshes = std::move(geometrySubMeshes);
        return true;
    }

    bool MeshRaytracingResources::Build(GraphicsDevice& device, ID3D12GraphicsCommandList4* commandList, const Mesh& mesh) {
        if (IsBuilt()) {
            return true;
        }
        ID3D12Device5* const raytracingDevice = device.GetRaytracingDevice();
        if (raytracingDevice == nullptr || commandList == nullptr) {
            ENGINE_LOG_ERROR("failed: the mesh's acceleration structure cannot be built (no raytracing device).");
            return false;
        }
        if (!EnsureViews(device, mesh)) {
            return false;
        }
        ID3D12Resource* const vertexBuffer = mesh.GetVertexBuffer();
        ID3D12Resource* const indexBuffer = mesh.GetIndexBuffer();
        // サブメッシュごとに 1 つの幾何。全部 OPAQUE（切り抜きは TLAS のインスタンスの旗で候補にする）
        std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geometries;
        const std::span<const SubMesh> subMeshes = mesh.GetSubMeshes();
        for (const std::uint32_t index : m_geometrySubMeshes) {
            const SubMesh& subMesh = subMeshes[index];
            D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
            geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
            geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
            geometry.Triangles.VertexBuffer.StartAddress = vertexBuffer->GetGPUVirtualAddress();
            geometry.Triangles.VertexBuffer.StrideInBytes = sizeof(VertexPositionNormalTexture);
            geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT; // 頂点の頭の位置だけを読む
            geometry.Triangles.VertexCount = mesh.GetVertexCount();
            geometry.Triangles.IndexBuffer = indexBuffer->GetGPUVirtualAddress() + static_cast<std::uint64_t>(subMesh.m_startIndex) * sizeof(std::uint32_t);
            geometry.Triangles.IndexCount = subMesh.m_indexCount;
            geometry.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
            geometries.push_back(geometry);
        }

        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
        inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        inputs.NumDescs = static_cast<UINT>(geometries.size());
        inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        inputs.pGeometryDescs = geometries.data();
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuild{};
        raytracingDevice->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuild);

        Microsoft::WRL::ComPtr<ID3D12Resource> accelerationStructure =
            CreateRaytracingBuffer(raytracingDevice, prebuild.ResultDataMaxSizeInBytes, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, L"MeshBlas");
        Microsoft::WRL::ComPtr<ID3D12Resource> scratch = CreateRaytracingBuffer(raytracingDevice, prebuild.ScratchDataSizeInBytes, D3D12_RESOURCE_STATE_COMMON, L"MeshBlasScratch");
        if (!accelerationStructure || !scratch) {
            // 作れた物を手放す（記録していないので、即座でよい物もあるが、手放し方を 1 つにそろえる）
            device.ReleaseLater(std::move(scratch));
            device.ReleaseLater(std::move(accelerationStructure));
            return false; // Error は CreateRaytracingBuffer が出す
        }

        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};
        build.Inputs = inputs;
        build.DestAccelerationStructureData = accelerationStructure->GetGPUVirtualAddress();
        build.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
        commandList->BuildRaytracingAccelerationStructure(&build, 0, nullptr);
        // 作業用の領域は、この命令を GPU が終えてから手放す
        device.ReleaseLater(std::move(scratch));
        m_accelerationStructure = std::move(accelerationStructure);
        return true;
    }

    void MeshRaytracingResources::Release(GraphicsDevice& device) {
        device.FreeDescriptorLater(m_indexBufferSrv);
        device.FreeDescriptorLater(m_vertexBufferSrv);
        device.ReleaseLater(std::move(m_accelerationStructure));
        m_accelerationStructure.Reset();
        m_indexBufferSrv = GpuDescriptor{};
        m_vertexBufferSrv = GpuDescriptor{};
        m_geometrySubMeshes.clear();
    }
} // namespace Engine
