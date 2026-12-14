#include "Engine/Graphics/SkinnedRaytracingResources.h"

#include <algorithm>
#include <format>
#include <utility>
#include <vector>

#include <d3d12.h>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshRaytracingResources.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        constexpr std::uint32_t kPositionStride = sizeof(float) * 3; ///< スキンした位置の大きさ（SkinPositionsCS の POSITION_SIZE）
        static_assert(SkinnedRaytracingResources::kCopyCount == GraphicsDevice::kFrameCount, "SkinnedRaytracingResources::kCopyCount must match GraphicsDevice::kFrameCount.");
    } // namespace

    SkinnedRaytracingResources::SkinnedRaytracingResources() = default;

    SkinnedRaytracingResources::~SkinnedRaytracingResources() { Release(); }

    bool SkinnedRaytracingResources::EnsurePositionBuffer(GraphicsDevice& device, const Mesh& mesh, std::uint32_t frameIndex) {
        ENGINE_ASSERT(frameIndex < kCopyCount, "frameIndex is out of range.");
        const std::uint64_t indexBufferAddress = mesh.GetIndexBuffer() != nullptr ? mesh.GetIndexBuffer()->GetGPUVirtualAddress() : 0;
        if (m_mesh != &mesh || m_vertexCount != mesh.GetVertexCount() || m_indexBufferAddress != indexBufferAddress) {
            // Mesh が替わった（か、初めて）。前の物を全部の組で手放して作り直す（BLAS も作り直し）
            Release();
            m_device = &device;
            m_mesh = &mesh;
            m_vertexCount = mesh.GetVertexCount();
            m_indexBufferAddress = indexBufferAddress;
        }
        FrameCopy& copy = m_copies[frameIndex];
        if (copy.m_positions) {
            return true;
        }
        copy.m_positions = CreateRaytracingBuffer(device.GetDevice(), static_cast<std::uint64_t>(m_vertexCount) * kPositionStride, D3D12_RESOURCE_STATE_COMMON, L"SkinnedPositions");
        return copy.m_positions != nullptr; // Error は CreateRaytracingBuffer が出す
    }

    ID3D12Resource* SkinnedRaytracingResources::GetPositionBuffer(std::uint32_t frameIndex) const {
        ENGINE_ASSERT(frameIndex < kCopyCount, "frameIndex is out of range.");
        return m_copies[frameIndex].m_positions.Get();
    }

    bool SkinnedRaytracingResources::BuildOrUpdate(GraphicsDevice& device, ID3D12GraphicsCommandList4* commandList, const Mesh& mesh, std::span<const std::uint32_t> geometrySubMeshes,
        std::uint32_t frameIndex) {
        ENGINE_ASSERT(frameIndex < kCopyCount, "frameIndex is out of range.");
        ID3D12Device5* const raytracingDevice = device.GetRaytracingDevice();
        FrameCopy& copy = m_copies[frameIndex];
        ENGINE_ASSERT(raytracingDevice != nullptr && commandList != nullptr && copy.m_positions != nullptr && m_mesh == &mesh, "BuildOrUpdate needs EnsurePositionBuffer first.");
        // 幾何は Mesh の BLAS と同じ並び（サブメッシュごと）で、頂点だけをこの組のスキンした位置にする
        std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geometries;
        geometries.reserve(geometrySubMeshes.size());
        const std::span<const SubMesh> subMeshes = mesh.GetSubMeshes();
        for (const std::uint32_t index : geometrySubMeshes) {
            const SubMesh& subMesh = subMeshes[index];
            D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
            geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
            geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
            geometry.Triangles.VertexBuffer.StartAddress = copy.m_positions->GetGPUVirtualAddress();
            geometry.Triangles.VertexBuffer.StrideInBytes = kPositionStride;
            geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
            geometry.Triangles.VertexCount = m_vertexCount;
            geometry.Triangles.IndexBuffer = m_indexBufferAddress + static_cast<std::uint64_t>(subMesh.m_startIndex) * sizeof(std::uint32_t);
            geometry.Triangles.IndexCount = subMesh.m_indexCount;
            geometry.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
            geometries.push_back(geometry);
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
        inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        // 毎フレーム更新する（更新は作り直しより速い。大きく動くと当たりの速さが落ちるが、揺れものの人形 1 体なら問題にならない見込み）。
        // 元は、最後に作るか更新した組の BLAS（1 つ前のフレームの姿勢。無ければ作る）
        inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE | D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
        inputs.NumDescs = static_cast<UINT>(geometries.size());
        inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        inputs.pGeometryDescs = geometries.data();
        if (m_accelerationStructureSize == 0) {
            // 大きさは Mesh ごとに 1 回だけ問い合わせる（全部の組で同じ入力。更新の作業用の領域の分も見る）
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuild{};
            raytracingDevice->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuild);
            m_accelerationStructureSize = prebuild.ResultDataMaxSizeInBytes;
            m_scratchSize = std::max(prebuild.ScratchDataSizeInBytes, prebuild.UpdateScratchDataSizeInBytes);
        }
        if (!copy.m_accelerationStructure) {
            copy.m_accelerationStructure = CreateRaytracingBuffer(device.GetDevice(), m_accelerationStructureSize, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, L"SkinnedBlas");
        }
        if (!m_scratch) {
            m_scratch = CreateRaytracingBuffer(device.GetDevice(), m_scratchSize, D3D12_RESOURCE_STATE_COMMON, L"SkinnedBlasScratch");
        }
        if (!copy.m_accelerationStructure || !m_scratch) {
            device.ReleaseLater(std::move(copy.m_accelerationStructure));
            device.ReleaseLater(std::move(m_scratch));
            return false; // Error は CreateRaytracingBuffer が出す
        }
        const ID3D12Resource* const source = m_lastBuiltIndex ? m_copies[*m_lastBuiltIndex].m_accelerationStructure.Get() : nullptr;
        if (source != nullptr) {
            inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};
        build.Inputs = inputs;
        build.DestAccelerationStructureData = copy.m_accelerationStructure->GetGPUVirtualAddress();
        // 更新は、元の BLAS（別の組の番地でよい。同じ組なら、その場で書き直す）を読んで、この組の BLAS に書く
        build.SourceAccelerationStructureData = source != nullptr ? m_copies[*m_lastBuiltIndex].m_accelerationStructure->GetGPUVirtualAddress() : 0;
        build.ScratchAccelerationStructureData = m_scratch->GetGPUVirtualAddress();
        commandList->BuildRaytracingAccelerationStructure(&build, 0, nullptr);
        m_lastBuiltIndex = frameIndex;
        return true;
    }

    std::uint64_t SkinnedRaytracingResources::GetAccelerationStructureAddress(std::uint32_t frameIndex) const {
        ENGINE_ASSERT(frameIndex < kCopyCount, "frameIndex is out of range.");
        const FrameCopy& copy = m_copies[frameIndex];
        return copy.m_accelerationStructure ? copy.m_accelerationStructure->GetGPUVirtualAddress() : 0;
    }

    void SkinnedRaytracingResources::Release() {
        if (m_device != nullptr) {
            m_device->ReleaseLater(std::move(m_scratch));
            for (FrameCopy& copy : m_copies) {
                m_device->ReleaseLater(std::move(copy.m_accelerationStructure));
                m_device->ReleaseLater(std::move(copy.m_positions));
            }
        }
        m_scratch.Reset();
        for (FrameCopy& copy : m_copies) {
            copy.m_accelerationStructure.Reset();
            copy.m_positions.Reset();
        }
        m_mesh = nullptr;
        m_indexBufferAddress = 0;
        m_vertexCount = 0;
        m_accelerationStructureSize = 0;
        m_scratchSize = 0;
        m_lastBuiltIndex.reset();
    }
} // namespace Engine
