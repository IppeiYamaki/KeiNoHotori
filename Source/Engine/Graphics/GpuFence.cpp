#include "Engine/Graphics/GpuFence.h"

#include <format>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    GpuFence::~GpuFence() { Finalize(); }

    bool GpuFence::Initialize(ID3D12Device* device) {
        if (m_fence) {
            return true;
        }
        ENGINE_ASSERT(device != nullptr, "device is null.");
        const HRESULT result = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(m_fence.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateFence (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_fence->SetName(L"GpuFence");
        // 自動でリセットするイベント（Wait が SetEventOnCompletion で立ててもらい、WaitForSingleObject で受ける）
        m_event = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (m_event == nullptr) {
            ENGINE_LOG_ERROR(std::format("failed: CreateEventW for the fence (error={}).", ::GetLastError()));
            Finalize();
            return false;
        }
        m_lastSignaledValue = 0;
        return true;
    }

    void GpuFence::Finalize() {
        if (m_event != nullptr) {
            ::CloseHandle(m_event);
            m_event = nullptr;
        }
        m_fence.Reset();
        m_lastSignaledValue = 0;
    }

    void GpuFence::Abandon() {
        if (m_event != nullptr) {
            ::CloseHandle(m_event);
            m_event = nullptr;
        }
        (void)m_fence.Detach(); // Release しない
        m_lastSignaledValue = 0;
    }

    std::uint64_t GpuFence::Signal(ID3D12CommandQueue* queue) {
        ENGINE_ASSERT(m_fence != nullptr, "GpuFence is not initialized.");
        ENGINE_ASSERT(queue != nullptr, "queue is null.");
        const std::uint64_t value = m_lastSignaledValue + 1;
        const HRESULT result = queue->Signal(m_fence.Get(), value);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12CommandQueue::Signal (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return m_lastSignaledValue;
        }
        m_lastSignaledValue = value;
        return value;
    }

    void GpuFence::Wait(std::uint64_t value) const {
        if (value == 0 || !m_fence || IsCompleted(value)) {
            return;
        }
        const HRESULT result = m_fence->SetEventOnCompletion(value, m_event);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Fence::SetEventOnCompletion (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return;
        }
        ::WaitForSingleObject(m_event, INFINITE);
    }

    void GpuFence::WaitOnQueue(ID3D12CommandQueue* queue, std::uint64_t value) const {
        ENGINE_ASSERT(m_fence != nullptr, "GpuFence is not initialized.");
        ENGINE_ASSERT(queue != nullptr, "queue is null.");
        if (value == 0 || !m_fence) {
            return;
        }
        // キューの中で、これより後に出した命令を、GPU がこの値を書くまで待たせる（別のキューの Signal を待つ。CPU は止まらない）
        const HRESULT result = queue->Wait(m_fence.Get(), value);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12CommandQueue::Wait (hr=0x{:08X}).", static_cast<unsigned int>(result)));
        }
    }

    bool GpuFence::IsCompleted(std::uint64_t value) const { return GetCompletedValue() >= value; }

    std::uint64_t GpuFence::GetCompletedValue() const { return m_fence ? m_fence->GetCompletedValue() : 0; }
} // namespace Engine
