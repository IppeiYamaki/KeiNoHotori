#include "Engine/Graphics/ResourceStateTracker.h"

#include <utility>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Utility/Assert.h"

namespace Engine {
    void ResourceStateTracker::Transition(TrackedResource& resource, D3D12_RESOURCE_STATES after) {
        ENGINE_ASSERT(resource.m_resource != nullptr, "ResourceStateTracker::Transition is called for a resource that is not created.");
        if (resource.m_resource == nullptr) {
            return;
        }
        // 記録の順で覚えている今の状態を after と入れ替え、元の状態を遷移の before にする（持ち主が before を手で書くと、ここを間違える。壊して確かめる 4）。
        // 同じ状態なら、入れ替えても何も変わらないので、ためない
        const D3D12_RESOURCE_STATES before = std::exchange(resource.m_state, after);
        if (before != after) {
            m_pendingBarriers.push_back(CD3DX12_RESOURCE_BARRIER::Transition(resource.m_resource.Get(), before, after));
        }
    }

    void ResourceStateTracker::UnorderedAccessBarrier(const TrackedResource& resource) {
        ENGINE_ASSERT(resource.m_resource != nullptr, "ResourceStateTracker::UnorderedAccessBarrier is called for a resource that is not created.");
        ENGINE_ASSERT(resource.m_state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS, "ResourceStateTracker::UnorderedAccessBarrier is called for a resource that is not in UNORDERED_ACCESS.");
        if (resource.m_resource == nullptr) {
            return;
        }
        m_pendingBarriers.push_back(CD3DX12_RESOURCE_BARRIER::UAV(resource.m_resource.Get()));
    }

    void ResourceStateTracker::Flush(ID3D12GraphicsCommandList* commandList) {
        if (!HasPendingBarriers()) {
            return;
        }
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        // まとめて 1 回で出す（ドライバーは、1 回の呼び出しの中の遷移をまとめて待ちと形の変換に直せる。1 つずつ出すと、そのたびに待つことがある）
        commandList->ResourceBarrier(static_cast<UINT>(m_pendingBarriers.size()), m_pendingBarriers.data());
        m_pendingBarriers.clear();
    }
} // namespace Engine
