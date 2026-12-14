#include "Engine/Graphics/GpuBuffer.h"

#include <cstring>
#include <format>
#include <optional>
#include <utility>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/ResourceUploader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief 生のバッファの 1 つの要素（R32_TYPELESS）のバイト数。
        constexpr std::uint32_t kRawElementSize = 4;

        /// @brief 全体のバイト数を 4 バイトの数にした値（生の見方の要素の数）。
        [[nodiscard]] std::uint32_t ToRawElementCount(const GpuBufferDesc& desc) {
            return static_cast<std::uint32_t>(static_cast<std::uint64_t>(desc.m_elementSize) * desc.m_elementCount / kRawElementSize);
        }

        /// @brief 既定のヒープのバッファを COMMON で作る。
        [[nodiscard]] Microsoft::WRL::ComPtr<ID3D12Resource> CreateDefaultBuffer(ID3D12Device* device, std::uint64_t byteSize, bool isUnorderedAccess, const std::wstring& name) {
            const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
            const CD3DX12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(byteSize, isUnorderedAccess ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE);
            Microsoft::WRL::ComPtr<ID3D12Resource> resource;
            // COMMON で作る（区切りの外の状態。写しのキューの CopyBufferRegion では COPY_DEST へ暗黙に昇格する）
            const HRESULT result = device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(resource.GetAddressOf()));
            TrackGpuMemory(resource.Get(), GpuMemoryCategory::Buffer); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the GPU buffer '{}' ({} bytes, hr=0x{:08X}).", WideToUtf8(name), byteSize,
                    static_cast<unsigned int>(result)));
                return nullptr;
            }
            (void)resource->SetName(name.c_str());
            return resource;
        }

        /// @brief 初めの中身を写す命令を、ResourceUploader の写しのリストに積む（Begin と End の間）。
        [[nodiscard]] bool RecordInitialUpload(ResourceUploader& uploader, ID3D12Resource* destination, std::span<const std::byte> data) {
            const std::optional<StagingAllocation> staging = uploader.TryAllocateStaging(data.size(), L"GpuBufferStaging");
            if (!staging) {
                return false; // Error は ResourceUploader が出す
            }
            std::memcpy(staging->m_cpu, data.data(), data.size());
            ID3D12GraphicsCommandList* const copyList = uploader.GetCopyCommandList();
            copyList->CopyBufferRegion(destination, 0, staging->m_resource, 0, data.size());
            // 写した後に COMMON へ戻す（写しのキューで触った資源は ExecuteCommandLists の終わりに COMMON へ減衰するが、内蔵の Intel の GPU ベースの検証は
            // 減衰を追わないので、明示の遷移で検証の追跡をそろえる。ResourceUploader::CreateBufferWithData と同じ）
            const CD3DX12_RESOURCE_BARRIER barrier = CD3DX12_RESOURCE_BARRIER::Transition(destination, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
            copyList->ResourceBarrier(1, &barrier);
            return true;
        }
    } // namespace

    std::string ValidateGpuBufferDesc(const GpuBufferDesc& desc, std::size_t initialDataSize) {
        if (desc.m_elementCount == 0) {
            return "the element count is 0";
        }
        if (desc.m_kind == GpuBufferKind::Raw && desc.m_elementSize != kRawElementSize) {
            return std::format("the element size of a raw buffer must be {} bytes ({})", kRawElementSize, desc.m_elementSize);
        }
        if (desc.m_kind == GpuBufferKind::Structured && (desc.m_elementSize == 0 || desc.m_elementSize % 4 != 0 || desc.m_elementSize > kMaxGpuBufferStructureSize)) {
            return std::format("the element size of a structured buffer must be a multiple of 4 from 4 to {} bytes ({})", kMaxGpuBufferStructureSize, desc.m_elementSize);
        }
        const std::uint64_t byteSize = static_cast<std::uint64_t>(desc.m_elementSize) * desc.m_elementCount;
        if (byteSize > kMaxGpuBufferBytes) {
            return std::format("the buffer is too large ({} bytes, {} at most)", byteSize, kMaxGpuBufferBytes);
        }
        if (initialDataSize != 0 && initialDataSize != byteSize) {
            return std::format("the initial data size ({} bytes) does not match the buffer size ({} bytes)", initialDataSize, byteSize);
        }
        return {};
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC MakeGpuBufferSrvDesc(const GpuBufferDesc& desc) {
        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Buffer.FirstElement = 0;
        if (desc.m_kind == GpuBufferKind::Raw) {
            // 生の見方は R32_TYPELESS と RAW の印で、要素は 4 バイト（ByteAddressBuffer）
            srvDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            srvDesc.Buffer.NumElements = ToRawElementCount(desc);
            srvDesc.Buffer.StructureByteStride = 0;
            srvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
        }
        else {
            srvDesc.Format = DXGI_FORMAT_UNKNOWN; // 構造化は UNKNOWN と要素の大きさ（StructuredBuffer<T>）
            srvDesc.Buffer.NumElements = desc.m_elementCount;
            srvDesc.Buffer.StructureByteStride = desc.m_elementSize;
            srvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
        }
        return srvDesc;
    }

    D3D12_UNORDERED_ACCESS_VIEW_DESC MakeGpuBufferUavDesc(const GpuBufferDesc& desc) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        uavDesc.Buffer.FirstElement = 0;
        uavDesc.Buffer.CounterOffsetInBytes = 0; // 数えの欄（カウンター）は使わない（数は生のバッファに InterlockedAdd で書く）
        if (desc.m_kind == GpuBufferKind::Raw) {
            uavDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            uavDesc.Buffer.NumElements = ToRawElementCount(desc);
            uavDesc.Buffer.StructureByteStride = 0;
            uavDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
        }
        else {
            uavDesc.Format = DXGI_FORMAT_UNKNOWN;
            uavDesc.Buffer.NumElements = desc.m_elementCount;
            uavDesc.Buffer.StructureByteStride = desc.m_elementSize;
            uavDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
        }
        return uavDesc;
    }

    std::unique_ptr<GpuBuffer> GpuBuffer::Create(GraphicsDevice& device, const GpuBufferDesc& desc, std::span<const std::byte> initialData) {
        ENGINE_ASSERT(!device.IsFrameOpen(), "GpuBuffer::Create is called inside a frame (the initial upload waits for the GPU).");
        const std::string error = ValidateGpuBufferDesc(desc, initialData.size());
        if (!error.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the GPU buffer '{}' cannot be created: {}.", WideToUtf8(desc.m_name), error));
            return nullptr;
        }
        const std::uint64_t byteSize = static_cast<std::uint64_t>(desc.m_elementSize) * desc.m_elementCount;
        Microsoft::WRL::ComPtr<ID3D12Resource> resource = CreateDefaultBuffer(device.GetDevice(), byteSize, desc.m_isUnorderedAccess, desc.m_name);
        if (resource == nullptr) {
            return nullptr;
        }

        // 初めの中身。呼ぶ側（AssetManager::LoadModel など）がまとめて Begin / End していれば、それに乗る（Texture と同じ）
        if (!initialData.empty()) {
            ResourceUploader& uploader = device.GetResourceUploader();
            const bool opensHere = !uploader.IsOpen();
            if (opensHere && !uploader.Begin()) {
                device.ReleaseLater(std::move(resource));
                return nullptr;
            }
            const bool isRecorded = RecordInitialUpload(uploader, resource.Get(), initialData);
            // 積んだ分を捨てるために、失敗しても End は呼ぶ（Error は ResourceUploader が出す）
            const bool isEnded = !opensHere || uploader.End();
            if (!isRecorded || !isEnded) {
                // 出したリストが参照したままかもしれないので、即座に Release せず遅延解放の列へ
                device.ReleaseLater(std::move(resource));
                return nullptr;
            }
        }

        // 枡（SRV は必ず、UAV は許すときだけ）。借りられなければ、借りた分と資源を遅延解放の列へ
        GpuDescriptorHeap& heap = device.GetGpuDescriptorHeap();
        const std::optional<GpuDescriptor> srv = heap.TryAllocate();
        std::optional<GpuDescriptor> uav;
        if (srv && desc.m_isUnorderedAccess) {
            uav = heap.TryAllocate();
        }
        if (!srv || (desc.m_isUnorderedAccess && !uav)) {
            if (srv) {
                device.FreeDescriptorLater(*srv);
            }
            device.ReleaseLater(std::move(resource));
            return nullptr; // Error は GpuDescriptorHeap が出す
        }
        const D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = MakeGpuBufferSrvDesc(desc);
        device.GetDevice()->CreateShaderResourceView(resource.Get(), &srvDesc, srv->m_cpu);
        if (uav) {
            const D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = MakeGpuBufferUavDesc(desc);
            device.GetDevice()->CreateUnorderedAccessView(resource.Get(), nullptr, &uavDesc, uav->m_cpu);
        }

        std::unique_ptr<GpuBuffer> buffer = std::make_unique<GpuBuffer>(ConstructKey{});
        buffer->m_device = &device;
        buffer->m_resource.m_resource = std::move(resource);
        buffer->m_resource.m_state = D3D12_RESOURCE_STATE_COMMON;
        buffer->m_srv = *srv;
        buffer->m_uav = uav.value_or(GpuDescriptor{});
        buffer->m_kind = desc.m_kind;
        buffer->m_elementSize = desc.m_elementSize;
        buffer->m_elementCount = desc.m_elementCount;
        return buffer;
    }

    GpuBuffer::~GpuBuffer() {
        if (m_device == nullptr) {
            return;
        }
        // GPU がまだ読んでいるかもしれないので、即座に手放さない（FW12-GPU-003）。空の枡は無視される
        m_device->FreeDescriptorLater(m_srv);
        m_device->FreeDescriptorLater(m_uav);
        if (m_resource.m_resource != nullptr) {
            m_device->ReleaseLater(std::move(m_resource.m_resource));
        }
    }

    std::uint32_t GpuBuffer::GetUavIndex() const {
        ENGINE_ASSERT(m_uav.IsValid(), "GpuBuffer::GetUavIndex is called for a buffer without unordered access.");
        return m_uav.m_index;
    }

    bool GpuBuffer::RecordWrite(GraphicsDevice& device, ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, std::span<const std::byte> bytes, std::uint64_t offset) {
        if (bytes.empty()) {
            return true;
        }
        const std::uint64_t byteSize = GetByteSize();
        if (offset > byteSize || bytes.size() > byteSize - offset) {
            ENGINE_LOG_ERROR(std::format("failed: the write to a GPU buffer is out of range (offset {}, {} bytes, buffer {} bytes).", offset, bytes.size(), byteSize));
            return false;
        }
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        const std::optional<UploadAllocation> allocation = device.GetUploadRing().TryAllocate(bytes.size());
        if (!allocation) {
            return false; // 溢れの Error は UploadRing が出す
        }
        std::memcpy(allocation->m_cpu, bytes.data(), bytes.size());
        // 今の状態から COPY_DEST へ移して写し、元の状態へ戻す（区切りの外なら COMMON → COPY_DEST → COMMON）
        const D3D12_RESOURCE_STATES previous = m_resource.m_state;
        tracker.Transition(m_resource, D3D12_RESOURCE_STATE_COPY_DEST);
        tracker.Flush(commandList);
        commandList->CopyBufferRegion(m_resource.m_resource.Get(), offset, device.GetUploadRing().GetResource(), allocation->m_offset, bytes.size());
        tracker.Transition(m_resource, previous);
        tracker.Flush(commandList);
        return true;
    }
} // namespace Engine
