#include "Engine/Graphics/ResourceUploader.h"

#include <cstring>
#include <format>
#include <thread>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief コマンドアロケーターとコマンドリストを 1 組作り、リストを閉じておく（失敗したら Error を出して false。作りかけは手放す）。
        [[nodiscard]] bool CreateClosedCommandList(ID3D12Device* device, D3D12_COMMAND_LIST_TYPE type, const wchar_t* allocatorName, const wchar_t* listName,
            Microsoft::WRL::ComPtr<ID3D12CommandAllocator>& outAllocator, Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>& outList) {
            HRESULT result = device->CreateCommandAllocator(type, IID_PPV_ARGS(outAllocator.ReleaseAndGetAddressOf()));
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandAllocator for the uploader (type {}, hr=0x{:08X}).", static_cast<int>(type), static_cast<unsigned int>(result)));
                return false;
            }
            result = device->CreateCommandList(0, type, outAllocator.Get(), nullptr, IID_PPV_ARGS(outList.ReleaseAndGetAddressOf()));
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandList for the uploader (type {}, hr=0x{:08X}).", static_cast<int>(type), static_cast<unsigned int>(result)));
                outAllocator.Reset();
                return false;
            }
            // 作った直後のリストは開いているので、Begin で Reset できるように閉じておく（GraphicsDevice のリストと同じ）
            result = outList->Close();
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12GraphicsCommandList::Close after creation for the uploader (type {}, hr=0x{:08X}).", static_cast<int>(type), static_cast<unsigned int>(result)));
                outList.Reset();
                outAllocator.Reset();
                return false;
            }
            (void)outAllocator->SetName(allocatorName);
            (void)outList->SetName(listName);
            return true;
        }

        /// @brief アロケーターとリストを Reset して開く（失敗したら Error を出して false）。
        [[nodiscard]] bool ResetCommandList(ID3D12CommandAllocator* allocator, ID3D12GraphicsCommandList* commandList, const char* which) {
            HRESULT result = allocator->Reset();
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12CommandAllocator::Reset for the uploader ({}, hr=0x{:08X}).", which, static_cast<unsigned int>(result)));
                return false;
            }
            result = commandList->Reset(allocator, nullptr);
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12GraphicsCommandList::Reset for the uploader ({}, hr=0x{:08X}).", which, static_cast<unsigned int>(result)));
                return false;
            }
            return true;
        }
    } // namespace

    ResourceUploader::~ResourceUploader() { Finalize(); }

    bool ResourceUploader::Initialize(ID3D12Device* device, ID3D12CommandQueue* directQueue, ID3D12CommandQueue* copyQueue, GpuFence& fence) {
        if (m_commandList) {
            return true;
        }
        ENGINE_ASSERT(device != nullptr, "device is null.");
        ENGINE_ASSERT(directQueue != nullptr, "directQueue is null.");
        ENGINE_ASSERT(copyQueue != nullptr, "copyQueue is null.");
        if (!CreateCommandObjects(device)) {
            return false;
        }
        if (!m_copyFence.Initialize(device)) {
            ReleaseCommandObjects(); // Error は GpuFence が出す
            return false;
        }
        m_ownerThread = std::this_thread::get_id();
        m_device = device;
        m_queue = directQueue;
        m_copyQueue = copyQueue;
        m_fence = &fence;
        m_isOpen = false;
        m_isUnusable = false;
        return true;
    }

    void ResourceUploader::Finalize() {
        if (m_isOpen) {
            // 出さずに捨てる
            (void)m_copyCommandList->Close();
            (void)m_commandList->Close();
            m_isOpen = false;
        }
        ReleaseStagingBuffers();
        ReleaseCommandObjects();
        m_copyFence.Finalize(); // End は写しの終わりまで待ってから戻るので、写しのキューに残っている仕事は無い
        m_fence = nullptr;
        m_copyQueue = nullptr;
        m_queue = nullptr;
        m_device = nullptr;
        m_isUnusable = false;
    }

    void ResourceUploader::Abandon() {
        AbandonStagingBuffers();
        (void)m_copyCommandList.Detach();
        (void)m_copyCommandAllocator.Detach();
        (void)m_commandList.Detach();
        (void)m_commandAllocator.Detach();
        m_copyFence.Abandon();
        m_isOpen = false;
        m_fence = nullptr;
        m_copyQueue = nullptr;
        m_queue = nullptr;
        m_device = nullptr;
        m_isUnusable = false;
    }

    bool ResourceUploader::Begin() {
        ENGINE_ASSERT(std::this_thread::get_id() == m_ownerThread, "ResourceUploader::Begin is called from a thread other than the one that initialized it (main thread only).");
        if (m_isUnusable) {
            // 呼ぶ側（Mesh と Texture）は Error を出さずに false を返すので、読み込みごとにここで出す（フレームごとには呼ばれない）
            ENGINE_LOG_ERROR("failed: ResourceUploader::Begin (the uploader command lists could not be recreated after a failed Close).");
            return false;
        }
        ENGINE_ASSERT(m_commandList != nullptr && m_copyCommandList != nullptr, "ResourceUploader is not initialized.");
        if (m_isOpen) {
            return true;
        }
        // 前の End が GPU を待ったか、何も積まずに出さずに閉じた（GPU が読んでいない）ので、どちらのアロケーターももう Reset できる
        if (!ResetCommandList(m_copyCommandAllocator.Get(), m_copyCommandList.Get(), "copy")) {
            return false;
        }
        if (!ResetCommandList(m_commandAllocator.Get(), m_commandList.Get(), "direct")) {
            (void)m_copyCommandList->Close(); // 開いた写しのリストは出さずに閉じる（次の Begin でまた Reset する）
            return false;
        }
        m_isOpen = true;
        m_hasRecorded = false;
        return true;
    }

    Microsoft::WRL::ComPtr<ID3D12Resource> ResourceUploader::CreateBufferWithData(std::span<const std::byte> data, const wchar_t* name) {
        ENGINE_ASSERT(m_isOpen, "ResourceUploader::CreateBufferWithData is called outside Begin and End.");
        if (!m_isOpen || data.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: cannot upload an empty buffer or outside Begin/End (size={}).", data.size()));
            return nullptr;
        }
        const CD3DX12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(data.size());
        // 既定のヒープ（GPU から見て速い。CPU からは直に書けない）。COMMON で作る（写しのキューの CopyBufferRegion で COPY_DEST へ、描くときの頂点・インデックスの読みへ暗黙に昇格する）
        const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
        Microsoft::WRL::ComPtr<ID3D12Resource> destination;
        HRESULT result = m_device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(destination.GetAddressOf()));
        TrackGpuMemory(destination.Get(), GpuMemoryCategory::Buffer); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for a default heap buffer ({} bytes, hr=0x{:08X}).", data.size(), static_cast<unsigned int>(result)));
            return nullptr;
        }
        (void)destination->SetName(name);
        // staging（アップロードヒープ）。書いて、コピーの命令を写しのリストに積む。End が GPU を待ってから手放す
        Microsoft::WRL::ComPtr<ID3D12Resource> staging = CreateStagingBuffer(data.size(), L"UploadStaging");
        if (staging == nullptr) {
            return nullptr;
        }
        const CD3DX12_RANGE readRange(0, 0);
        void* mapped = nullptr;
        result = staging->Map(0, &readRange, &mapped);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Resource::Map for a staging buffer (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return nullptr;
        }
        std::memcpy(mapped, data.data(), data.size());
        staging->Unmap(0, nullptr);
        m_hasRecorded = true;
        m_copyCommandList->CopyBufferRegion(destination.Get(), 0, staging.Get(), 0, data.size());
        // 写した後に COMMON へ戻す遷移を写しのリストに書く。写しのキューで触った資源は ExecuteCommandLists の終わりに COMMON へ減衰するので仕様の上では要らないが、
        // 内蔵の Intel の GPU ベースの検証は減衰を追わず、次のフレームの最初の Draw で「COPY_DEST のまま」と報告する（#942）。明示の遷移で、検証の追跡を GPU によらずそろえる
        const CD3DX12_RESOURCE_BARRIER barrier = CD3DX12_RESOURCE_BARRIER::Transition(destination.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
        m_copyCommandList->ResourceBarrier(1, &barrier);
        m_stagingBuffers.push_back(StagingBuffer{ std::move(staging), false });
        return destination;
    }

    std::optional<StagingAllocation> ResourceUploader::TryAllocateStaging(std::uint64_t size, const wchar_t* name) {
        ENGINE_ASSERT(m_isOpen, "ResourceUploader::TryAllocateStaging is called outside Begin and End.");
        if (!m_isOpen || size == 0) {
            ENGINE_LOG_ERROR(std::format("failed: cannot allocate an empty staging buffer or outside Begin/End (size={}).", size));
            return std::nullopt;
        }
        Microsoft::WRL::ComPtr<ID3D12Resource> staging = CreateStagingBuffer(size, name);
        if (staging == nullptr) {
            return std::nullopt;
        }
        // Map したまま貸す（CPU は書くだけで読まないので、読む範囲は (0, 0)）。End が Unmap してから手放す
        const CD3DX12_RANGE readRange(0, 0);
        void* mapped = nullptr;
        const HRESULT result = staging->Map(0, &readRange, &mapped);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Resource::Map for a staging buffer (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return std::nullopt;
        }
        StagingAllocation allocation;
        allocation.m_resource = staging.Get();
        allocation.m_cpu = mapped;
        m_stagingBuffers.push_back(StagingBuffer{ std::move(staging), true });
        m_hasRecorded = true; // 借りた側が、この staging から写す命令を積む
        return allocation;
    }

    ID3D12GraphicsCommandList* ResourceUploader::GetCopyCommandList() {
        ENGINE_ASSERT(m_isOpen, "ResourceUploader::GetCopyCommandList is called outside Begin and End.");
        m_hasRecorded = true; // 借りた側が命令を積む
        return m_copyCommandList.Get();
    }

    ID3D12GraphicsCommandList* ResourceUploader::GetCommandList() {
        ENGINE_ASSERT(m_isOpen, "ResourceUploader::GetCommandList is called outside Begin and End.");
        m_hasRecorded = true; // 借りた側が命令を積む
        return m_commandList.Get();
    }

    bool ResourceUploader::End() {
        if (!m_isOpen) {
            return true;
        }
        m_isOpen = false;
        // 2 本とも閉じてから出す（どちらかが閉じられなければ、どちらも出さない）
        const HRESULT copyResult = m_copyCommandList->Close();
        const HRESULT directResult = m_commandList->Close();
        if (FAILED(copyResult) || FAILED(directResult)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12GraphicsCommandList::Close for the uploader (copy hr=0x{:08X}, direct hr=0x{:08X}).", static_cast<unsigned int>(copyResult),
                static_cast<unsigned int>(directResult)));
            ReleaseStagingBuffers();
            // 閉じられなかったリストは、次の Begin の Reset も E_INVALIDARG で失敗し続ける。出していないリストと、前の End が GPU を待ったアロケーターは
            // GPU が読んでいないので、すぐに手放して 2 本とも作り直す（読み込みのリストはフレームをまたぐ状態を持たないので、作り直せば次の Begin が通る）
            ReleaseCommandObjects();
            m_isUnusable = !CreateCommandObjects(m_device);
            return false;
        }
        // 何も積んでいない束（キャッシュに当たった LoadModel など）は、出さず待たずに閉じる（8e の ①。出すと、写しの無いリストのために、直接のキューの
        // 前のフレームの仕事まで CPU で待つ）。閉じただけのリストとアロケーターは GPU が読んでいないので、次の Begin がそのまま Reset できる
        if (!m_hasRecorded) {
            ReleaseStagingBuffers();
            return true;
        }
        // 写しのリストを写しのキューに出し、直接のキューは GPU 側で写しの終わりを待ってから後処理のリストを出す（FW12-GPU-009。CPU はここでは待たない）
        ID3D12CommandList* const copyLists[] = { m_copyCommandList.Get() };
        m_copyQueue->ExecuteCommandLists(1, copyLists);
        const std::uint64_t copyValue = m_copyFence.Signal(m_copyQueue);
        m_copyFence.WaitOnQueue(m_queue, copyValue);
        ID3D12CommandList* const directLists[] = { m_commandList.Get() };
        m_queue->ExecuteCommandLists(1, directLists);
        // 写し終わるまで（直接のキューの後処理まで）待ってから staging を手放す（待たずに手放すと、GPU が読んでいる途中の資源を Release することになる）
        m_fence->Wait(m_fence->Signal(m_queue));
        // 待っている間にデバイスが落ちると、フェンスは UINT64_MAX で終わる（GraphicsDevice::WaitForGpu と同じ印）。終わらなかったリストが参照する staging は
        // Unmap も Release もせずに捨てる（Abandon と同じ方針。GraphicsDevice は次の BeginFrame で落ちたことを知り、Finalize で全部を捨てる）
        if (m_fence->GetCompletedValue() == UINT64_MAX && FAILED(m_device->GetDeviceRemovedReason())) {
            AbandonStagingBuffers();
            ENGINE_LOG_ERROR("failed: ResourceUploader::End (the graphics device was removed while waiting for the copies).");
            return false;
        }
        ReleaseStagingBuffers();
        return true;
    }

    bool ResourceUploader::CreateCommandObjects(ID3D12Device* device) {
        if (!CreateClosedCommandList(device, D3D12_COMMAND_LIST_TYPE_DIRECT, L"UploaderCommandAllocator", L"UploaderCommandList", m_commandAllocator, m_commandList)) {
            return false;
        }
        if (!CreateClosedCommandList(device, D3D12_COMMAND_LIST_TYPE_COPY, L"UploaderCopyCommandAllocator", L"UploaderCopyCommandList", m_copyCommandAllocator, m_copyCommandList)) {
            m_commandList.Reset();
            m_commandAllocator.Reset();
            return false;
        }
        return true;
    }

    void ResourceUploader::ReleaseCommandObjects() {
        m_copyCommandList.Reset();
        m_copyCommandAllocator.Reset();
        m_commandList.Reset();
        m_commandAllocator.Reset();
    }

    Microsoft::WRL::ComPtr<ID3D12Resource> ResourceUploader::CreateStagingBuffer(std::uint64_t size, const wchar_t* name) const {
        const CD3DX12_HEAP_PROPERTIES uploadHeap(D3D12_HEAP_TYPE_UPLOAD);
        const CD3DX12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(size);
        Microsoft::WRL::ComPtr<ID3D12Resource> staging;
        const HRESULT result = m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(staging.GetAddressOf()));
        TrackGpuMemory(staging.Get(), GpuMemoryCategory::Upload); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for a staging buffer ({} bytes, hr=0x{:08X}).", size, static_cast<unsigned int>(result)));
            return nullptr;
        }
        (void)staging->SetName(name);
        return staging;
    }

    void ResourceUploader::AbandonStagingBuffers() {
        for (StagingBuffer& staging : m_stagingBuffers) {
            (void)staging.m_resource.Detach(); // Unmap も Release もしない
        }
        m_stagingBuffers.clear();
    }

    void ResourceUploader::ReleaseStagingBuffers() {
        for (StagingBuffer& staging : m_stagingBuffers) {
            if (staging.m_isMapped) {
                staging.m_resource->Unmap(0, nullptr);
            }
        }
        m_stagingBuffers.clear();
    }
} // namespace Engine
