#include "Engine/Graphics/GpuMemoryTracker.h"

#include <atomic>

#include <wrl/client.h>

namespace Engine {
    namespace {
        /// @brief 見張りを付ける私的なデータの印（FW12 の中だけで使う GUID）。
        constexpr GUID kGpuMemoryTagGuid = { 0x6c1f9e52, 0x3b7a, 0x4d2e, { 0x9a, 0x41, 0x0e, 0x5d, 0x8c, 0x27, 0xb3, 0x96 } };

        /// @brief アダプターが UMA か（0 = まだ調べていない、1 = UMA でない、2 = UMA。プロセスに 1 つのデバイスの決まりなので、最初の 1 回で決める）。
        std::atomic<int> s_umaState{ 0 };

        [[nodiscard]] bool IsUma(ID3D12Device* device) {
            int state = s_umaState.load(std::memory_order_relaxed);
            if (state == 0) {
                D3D12_FEATURE_DATA_ARCHITECTURE architecture{};
                const bool isUma = SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE, &architecture, sizeof(architecture))) && architecture.UMA != FALSE;
                state = isUma ? 2 : 1;
                s_umaState.store(state, std::memory_order_relaxed);
            }
            return state == 2;
        }

        /// @brief 資源に付いた見張り（無ければ nullptr。AddRef した物を返す）。
        [[nodiscard]] Microsoft::WRL::ComPtr<IUnknown> FindTag(ID3D12Object* object) {
            Microsoft::WRL::ComPtr<IUnknown> tag;
            UINT size = sizeof(IUnknown*);
            IUnknown* raw = nullptr;
            if (SUCCEEDED(object->GetPrivateData(kGpuMemoryTagGuid, &size, &raw)) && size == sizeof(IUnknown*) && raw != nullptr) {
                tag.Attach(raw); // GetPrivateData が AddRef した参照
            }
            return tag;
        }
    } // namespace

    void TrackGpuMemory(ID3D12Resource* resource, GpuMemoryCategory category) {
        if (resource == nullptr || FindTag(resource)) {
            return;
        }
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        if (FAILED(resource->GetDevice(IID_PPV_ARGS(device.GetAddressOf())))) {
            return;
        }
        const D3D12_RESOURCE_DESC desc = resource->GetDesc();
        const D3D12_RESOURCE_ALLOCATION_INFO info = device->GetResourceAllocationInfo(0, 1, &desc);
        if (info.SizeInBytes == UINT64_MAX) {
            return; // 大きさが分からない（記述が誤り。作れた資源では起きない）
        }
        // ヒープの種類（スワップチェーンの裏のバッファのように取れない物は DEFAULT とみなす）
        D3D12_HEAP_PROPERTIES heapProperties{};
        D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_NONE;
        const bool hasHeap = SUCCEEDED(resource->GetHeapProperties(&heapProperties, &heapFlags));
        const bool isCpuHeap = hasHeap && (heapProperties.Type == D3D12_HEAP_TYPE_UPLOAD || heapProperties.Type == D3D12_HEAP_TYPE_READBACK);
        const GpuMemoryPool pool = isCpuHeap && !IsUma(device.Get()) ? GpuMemoryPool::NonLocal : GpuMemoryPool::Local;
        const Microsoft::WRL::ComPtr<IUnknown> tag = CreateGpuMemoryTag(GetGpuMemoryCounters(), category, pool, info.SizeInBytes);
        // 資源が見張りの参照を持つ（資源が消える時に手放され、見張りが引く）。付けられなければ、ここで tag が消えて引く
        (void)resource->SetPrivateDataInterface(kGpuMemoryTagGuid, tag.Get());
    }

    std::uint64_t FindTrackedGpuMemoryBytes(IUnknown* object) {
        if (object == nullptr) {
            return 0;
        }
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        if (FAILED(object->QueryInterface(IID_PPV_ARGS(resource.GetAddressOf())))) {
            return 0; // 資源でない（PSO など）
        }
        const Microsoft::WRL::ComPtr<IUnknown> tag = FindTag(resource.Get());
        return GetGpuMemoryTagBytes(tag.Get());
    }
} // namespace Engine
