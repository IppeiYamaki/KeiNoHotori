#include "Engine/Graphics/ComputeTexture.h"

#include <format>
#include <optional>
#include <utility>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    std::uint32_t GetComputeTextureBytesPerTexel(ComputeTextureFormat format) {
        switch (format) {
        case ComputeTextureFormat::R8Unorm:
            return 1;
        case ComputeTextureFormat::R8G8Unorm:
        case ComputeTextureFormat::R16Float:
            return 2;
        case ComputeTextureFormat::R8G8B8A8Unorm:
        case ComputeTextureFormat::R16G16Float:
        case ComputeTextureFormat::R11G11B10Float:
        case ComputeTextureFormat::R32Float:
            return 4;
        case ComputeTextureFormat::R16G16B16A16Float:
            return 8;
        }
        return 0;
    }

    std::uint64_t GetComputeTextureByteSize(const ComputeTextureDesc& desc) {
        return static_cast<std::uint64_t>(desc.m_width) * desc.m_height * desc.m_depth * GetComputeTextureBytesPerTexel(desc.m_format);
    }

    std::string ValidateComputeTextureDesc(const ComputeTextureDesc& desc) {
        if (desc.m_dimension != ComputeTextureDimension::Texture2D && desc.m_dimension != ComputeTextureDimension::Texture3D) {
            return std::format("the dimension is unknown ({})", static_cast<unsigned int>(desc.m_dimension));
        }
        if (GetComputeTextureBytesPerTexel(desc.m_format) == 0) {
            return std::format("the format is unknown ({})", static_cast<unsigned int>(desc.m_format));
        }
        if (desc.m_width == 0 || desc.m_height == 0 || desc.m_depth == 0) {
            return std::format("the size must be at least 1 ({} x {} x {})", desc.m_width, desc.m_height, desc.m_depth);
        }
        if (desc.m_dimension == ComputeTextureDimension::Texture2D) {
            if (desc.m_depth != 1) {
                return std::format("the depth of a 2D texture must be 1 ({})", desc.m_depth);
            }
            if (desc.m_width > kMaxComputeTexture2DSize || desc.m_height > kMaxComputeTexture2DSize) {
                return std::format("a 2D texture is too large ({} x {}, {} at most)", desc.m_width, desc.m_height, kMaxComputeTexture2DSize);
            }
        }
        else if (desc.m_width > kMaxComputeTexture3DSize || desc.m_height > kMaxComputeTexture3DSize || desc.m_depth > kMaxComputeTexture3DSize) {
            return std::format("a 3D texture is too large ({} x {} x {}, {} at most)", desc.m_width, desc.m_height, desc.m_depth, kMaxComputeTexture3DSize);
        }
        const std::uint64_t byteSize = GetComputeTextureByteSize(desc);
        if (byteSize > kMaxComputeTextureBytes) {
            return std::format("the texture is too large ({} bytes, {} at most)", byteSize, kMaxComputeTextureBytes);
        }
        return {};
    }

    DXGI_FORMAT ToComputeTextureDxgiFormat(ComputeTextureFormat format) {
        switch (format) {
        case ComputeTextureFormat::R8Unorm:
            return DXGI_FORMAT_R8_UNORM;
        case ComputeTextureFormat::R8G8Unorm:
            return DXGI_FORMAT_R8G8_UNORM;
        case ComputeTextureFormat::R8G8B8A8Unorm:
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        case ComputeTextureFormat::R16Float:
            return DXGI_FORMAT_R16_FLOAT;
        case ComputeTextureFormat::R16G16Float:
            return DXGI_FORMAT_R16G16_FLOAT;
        case ComputeTextureFormat::R16G16B16A16Float:
            return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case ComputeTextureFormat::R11G11B10Float:
            return DXGI_FORMAT_R11G11B10_FLOAT;
        case ComputeTextureFormat::R32Float:
            return DXGI_FORMAT_R32_FLOAT;
        }
        return DXGI_FORMAT_UNKNOWN;
    }

    D3D12_RESOURCE_DESC MakeComputeTextureResourceDesc(const ComputeTextureDesc& desc) {
        const DXGI_FORMAT format = ToComputeTextureDxgiFormat(desc.m_format);
        if (desc.m_dimension == ComputeTextureDimension::Texture3D) {
            return CD3DX12_RESOURCE_DESC::Tex3D(format, desc.m_width, desc.m_height, static_cast<UINT16>(desc.m_depth), 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        }
        return CD3DX12_RESOURCE_DESC::Tex2D(format, desc.m_width, desc.m_height, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC MakeComputeTextureSrvDesc(const ComputeTextureDesc& desc) {
        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = ToComputeTextureDxgiFormat(desc.m_format);
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if (desc.m_dimension == ComputeTextureDimension::Texture3D) {
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            srvDesc.Texture3D.MostDetailedMip = 0;
            srvDesc.Texture3D.MipLevels = 1;
        }
        else {
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MostDetailedMip = 0;
            srvDesc.Texture2D.MipLevels = 1;
        }
        return srvDesc;
    }

    D3D12_UNORDERED_ACCESS_VIEW_DESC MakeComputeTextureUavDesc(const ComputeTextureDesc& desc) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.Format = ToComputeTextureDxgiFormat(desc.m_format);
        if (desc.m_dimension == ComputeTextureDimension::Texture3D) {
            uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
            uavDesc.Texture3D.MipSlice = 0;
            uavDesc.Texture3D.FirstWSlice = 0;
            uavDesc.Texture3D.WSize = desc.m_depth;
        }
        else {
            uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            uavDesc.Texture2D.MipSlice = 0;
        }
        return uavDesc;
    }

    std::unique_ptr<ComputeTexture> ComputeTexture::Create(GraphicsDevice& device, const ComputeTextureDesc& desc) {
        const std::string error = ValidateComputeTextureDesc(desc);
        if (!error.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the compute texture '{}' cannot be created: {}.", WideToUtf8(desc.m_name), error));
            return nullptr;
        }
        // 計算シェーダーが最初に書くので、UNORDERED_ACCESS で作る（EnvironmentMap と同じ）
        const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
        const D3D12_RESOURCE_DESC resourceDesc = MakeComputeTextureResourceDesc(desc);
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        const HRESULT result = device.GetDevice()->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(resource.GetAddressOf()));
        TrackGpuMemory(resource.Get(), GpuMemoryCategory::ComputeTexture); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the compute texture '{}' ({} x {} x {}, hr=0x{:08X}).", WideToUtf8(desc.m_name),
                desc.m_width, desc.m_height, desc.m_depth, static_cast<unsigned int>(result)));
            return nullptr;
        }
        (void)resource->SetName(desc.m_name.c_str());

        // 枡（SRV と UAV）。借りられなければ、借りた分と資源を遅延解放の列へ
        GpuDescriptorHeap& heap = device.GetGpuDescriptorHeap();
        const std::optional<GpuDescriptor> srv = heap.TryAllocate();
        std::optional<GpuDescriptor> uav;
        if (srv) {
            uav = heap.TryAllocate();
        }
        if (!srv || !uav) {
            if (srv) {
                device.FreeDescriptorLater(*srv);
            }
            device.ReleaseLater(std::move(resource));
            return nullptr; // Error は GpuDescriptorHeap が出す
        }
        const D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = MakeComputeTextureSrvDesc(desc);
        device.GetDevice()->CreateShaderResourceView(resource.Get(), &srvDesc, srv->m_cpu);
        const D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = MakeComputeTextureUavDesc(desc);
        device.GetDevice()->CreateUnorderedAccessView(resource.Get(), nullptr, &uavDesc, uav->m_cpu);

        std::unique_ptr<ComputeTexture> texture = std::make_unique<ComputeTexture>(ConstructKey{});
        texture->m_device = &device;
        texture->m_desc = desc;
        texture->m_resource.m_resource = std::move(resource);
        texture->m_resource.m_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        texture->m_srv = *srv;
        texture->m_uav = *uav;
        return texture;
    }

    ComputeTexture::~ComputeTexture() {
        if (m_device == nullptr) {
            return;
        }
        // GPU がまだ使っているかもしれないので、即座に手放さない（FW12-GPU-003）
        m_device->FreeDescriptorLater(m_srv);
        m_device->FreeDescriptorLater(m_uav);
        if (m_resource.m_resource != nullptr) {
            m_device->ReleaseLater(std::move(m_resource.m_resource));
        }
    }
} // namespace Engine
