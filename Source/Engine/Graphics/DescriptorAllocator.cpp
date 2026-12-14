#include "Engine/Graphics/DescriptorAllocator.h"

#include <format>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    DescriptorAllocator::~DescriptorAllocator() { Finalize(); }

    bool DescriptorAllocator::Initialize(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, std::uint32_t capacity, const wchar_t* name) {
        if (m_heap) {
            return true;
        }
        ENGINE_ASSERT(device != nullptr, "device is null.");
        if (capacity == 0) {
            ENGINE_LOG_ERROR("failed: the capacity of the descriptor heap must be positive.");
            return false;
        }
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = type;
        desc.NumDescriptors = capacity;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE; // シェーダーから見えない（CPU だけで読み書きする保管用）
        desc.NodeMask = 0;
        const HRESULT result = device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(m_heap.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateDescriptorHeap (type={}, capacity={}, hr=0x{:08X}).", static_cast<int>(type), capacity, static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_heap->SetName(name);
        m_start = m_heap->GetCPUDescriptorHandleForHeapStart();
        m_incrementSize = device->GetDescriptorHandleIncrementSize(type);
        m_capacity = capacity;
        m_nextFreshIndex = 0;
        m_freeIndices.clear();
        m_ownerThread = std::this_thread::get_id();
        return true;
    }

    void DescriptorAllocator::Finalize() {
        m_heap.Reset();
        m_start = {};
        m_incrementSize = 0;
        m_capacity = 0;
        m_nextFreshIndex = 0;
        m_freeIndices.clear();
    }

    void DescriptorAllocator::Abandon() {
        (void)m_heap.Detach(); // Release しない
        m_start = {};
        m_incrementSize = 0;
        m_capacity = 0;
        m_nextFreshIndex = 0;
        m_freeIndices.clear();
    }

    std::optional<DescriptorHandle> DescriptorAllocator::TryAllocate() {
        ENGINE_ASSERT(m_heap != nullptr, "DescriptorAllocator is not initialized.");
        ENGINE_ASSERT(std::this_thread::get_id() == m_ownerThread, "DescriptorAllocator::TryAllocate is called from a thread other than the one that initialized it (main thread only).");
        std::uint32_t index = 0;
        if (!m_freeIndices.empty()) {
            index = m_freeIndices.back();
            m_freeIndices.pop_back();
        }
        else if (m_nextFreshIndex < m_capacity) {
            index = m_nextFreshIndex;
            ++m_nextFreshIndex;
        }
        else {
            ENGINE_LOG_ERROR(std::format("The descriptor heap is full ({} descriptors).", m_capacity));
            return std::nullopt;
        }
        DescriptorHandle handle;
        handle.m_index = index;
        handle.m_cpu.ptr = m_start.ptr + static_cast<SIZE_T>(index) * m_incrementSize;
        return handle;
    }

    void DescriptorAllocator::Free(const DescriptorHandle& handle) {
        if (!handle.IsValid() || !m_heap) {
            return;
        }
        ENGINE_ASSERT(handle.m_index < m_nextFreshIndex, "The descriptor was not allocated from this heap.");
        ENGINE_ASSERT(std::this_thread::get_id() == m_ownerThread, "DescriptorAllocator::Free is called from a thread other than the one that initialized it (main thread only).");
        m_freeIndices.push_back(handle.m_index);
    }
} // namespace Engine
