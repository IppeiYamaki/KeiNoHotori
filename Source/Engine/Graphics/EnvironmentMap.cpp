#include "Engine/Graphics/EnvironmentMap.h"

#include <format>
#include <optional>
#include <utility>

#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

namespace Engine {
    EnvironmentMap::~EnvironmentMap() { Destroy(); }

    bool EnvironmentMap::Create(GraphicsDevice& device) {
        Destroy();
        m_device = &device;
        ID3D12Device* const d3dDevice = device.GetDevice();
        // 計算シェーダーが UAV で書くので、UNORDERED_ACCESS で作る（遷移は EnvironmentLighting が Tracker で張る）
        const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
        const CD3DX12_RESOURCE_DESC cubeDesc = CD3DX12_RESOURCE_DESC::Tex2D(kFormat, kCubeSize, kCubeSize, kFaceCount, kMipCount, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        HRESULT result =
            d3dDevice->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &cubeDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(m_cube.m_resource.GetAddressOf()));
            TrackGpuMemory(m_cube.m_resource.Get(), GpuMemoryCategory::EnvironmentMap); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the environment cube map ({} x {}, {} mips, hr=0x{:08X}).", kCubeSize, kCubeSize, kMipCount,
                static_cast<unsigned int>(result)));
            Destroy();
            return false;
        }
        m_cube.m_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        (void)m_cube.m_resource->SetName(L"EnvironmentCube");
        const CD3DX12_RESOURCE_DESC harmonicsDesc = CD3DX12_RESOURCE_DESC::Tex2D(kFormat, kHarmonicsCount, 1, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        result = d3dDevice->CreateCommittedResource(
            &heap, D3D12_HEAP_FLAG_NONE, &harmonicsDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(m_harmonics.m_resource.GetAddressOf())
        );
        TrackGpuMemory(m_harmonics.m_resource.Get(), GpuMemoryCategory::EnvironmentMap); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the environment harmonics (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            Destroy();
            return false;
        }
        m_harmonics.m_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        (void)m_harmonics.m_resource->SetName(L"EnvironmentHarmonics");
        if (!AllocateDescriptors(device)) {
            Destroy();
            return false;
        }
        CreateViews(device);
        return true;
    }

    void EnvironmentMap::Destroy() {
        if (m_device == nullptr) {
            return;
        }
#if ENGINE_DEBUG_TOOLS
        if (m_cubeArraySrv.IsValid()) {
            m_device->FreeDescriptorLater(m_cubeArraySrv);
        }
        m_cubeArraySrv = GpuDescriptor{};
#endif
        for (GpuDescriptor* const descriptor : { &m_cubeSrv, &m_harmonicsSrv, &m_harmonicsUav }) {
            if (descriptor->IsValid()) {
                m_device->FreeDescriptorLater(*descriptor);
            }
            *descriptor = GpuDescriptor{};
        }
        for (GpuDescriptor& descriptor : m_cubeMipUavs) {
            if (descriptor.IsValid()) {
                m_device->FreeDescriptorLater(descriptor);
            }
            descriptor = GpuDescriptor{};
        }
        if (m_cube.m_resource != nullptr) {
            m_device->ReleaseLater(std::move(m_cube.m_resource));
        }
        if (m_harmonics.m_resource != nullptr) {
            m_device->ReleaseLater(std::move(m_harmonics.m_resource));
        }
        m_cube = TrackedResource{};
        m_harmonics = TrackedResource{};
        m_device = nullptr;
    }

    std::uint32_t EnvironmentMap::GetCubeMipUavIndex(std::uint32_t mip) const {
        ENGINE_ASSERT(mip < kMipCount, "EnvironmentMap::GetCubeMipUavIndex: the mip is out of range.");
        return m_cubeMipUavs[mip < kMipCount ? mip : 0].m_index;
    }

    bool EnvironmentMap::AllocateDescriptors(GraphicsDevice& device) {
        GpuDescriptorHeap& heap = device.GetGpuDescriptorHeap();
        const auto allocate = [&heap](GpuDescriptor& outDescriptor) {
            const std::optional<GpuDescriptor> descriptor = heap.TryAllocate();
            if (descriptor) {
                outDescriptor = *descriptor;
            }
            return descriptor.has_value();
        };
        if (!allocate(m_cubeSrv) || !allocate(m_harmonicsSrv) || !allocate(m_harmonicsUav)) {
            return false; // 借りた物は Destroy が返す（Error は GpuDescriptorHeap が出す）
        }
#if ENGINE_DEBUG_TOOLS
        // Debug の途中の的の窓が面とミップを読む配列の SRV（Release では借りない。FW12-DBG-001）
        if (!allocate(m_cubeArraySrv)) {
            return false;
        }
#endif
        for (GpuDescriptor& descriptor : m_cubeMipUavs) {
            if (!allocate(descriptor)) {
                return false;
            }
        }
        return true;
    }

    void EnvironmentMap::CreateViews(GraphicsDevice& device) {
        ID3D12Device* const d3dDevice = device.GetDevice();
        // キューブの SRV（読む側。全部のミップ）と、面とミップを 1 枚ずつ読む配列の SRV（Debug の窓）
        D3D12_SHADER_RESOURCE_VIEW_DESC cubeSrv{};
        cubeSrv.Format = kFormat;
        cubeSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
        cubeSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        cubeSrv.TextureCube.MostDetailedMip = 0;
        cubeSrv.TextureCube.MipLevels = kMipCount;
        d3dDevice->CreateShaderResourceView(m_cube.m_resource.Get(), &cubeSrv, m_cubeSrv.m_cpu);
#if ENGINE_DEBUG_TOOLS
        D3D12_SHADER_RESOURCE_VIEW_DESC arraySrv{};
        arraySrv.Format = kFormat;
        arraySrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        arraySrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        arraySrv.Texture2DArray.MostDetailedMip = 0;
        arraySrv.Texture2DArray.MipLevels = kMipCount;
        arraySrv.Texture2DArray.FirstArraySlice = 0;
        arraySrv.Texture2DArray.ArraySize = kFaceCount;
        d3dDevice->CreateShaderResourceView(m_cube.m_resource.Get(), &arraySrv, m_cubeArraySrv.m_cpu);
#endif
        // ミップごとの UAV（6 面の配列。計算シェーダーの Z が面）
        for (std::uint32_t mip = 0; mip < kMipCount; ++mip) {
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
            uav.Format = kFormat;
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
            uav.Texture2DArray.MipSlice = mip;
            uav.Texture2DArray.FirstArraySlice = 0;
            uav.Texture2DArray.ArraySize = kFaceCount;
            d3dDevice->CreateUnorderedAccessView(m_cube.m_resource.Get(), nullptr, &uav, m_cubeMipUavs[mip].m_cpu);
        }
        // 球面調和（9 × 1 の 2D。SRV は資源の形のまま）
        d3dDevice->CreateShaderResourceView(m_harmonics.m_resource.Get(), nullptr, m_harmonicsSrv.m_cpu);
        D3D12_UNORDERED_ACCESS_VIEW_DESC harmonicsUav{};
        harmonicsUav.Format = kFormat;
        harmonicsUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        d3dDevice->CreateUnorderedAccessView(m_harmonics.m_resource.Get(), nullptr, &harmonicsUav, m_harmonicsUav.m_cpu);
    }
} // namespace Engine
