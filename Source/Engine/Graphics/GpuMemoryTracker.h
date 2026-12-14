#pragma once

#include <cstdint>

#include <d3d12.h>
#include <unknwn.h>

#include "Engine/Graphics/GpuMemoryCounters.h"

namespace Engine {
    /// @brief 作った資源を GPU のメモリーの見積もりに数える（Backlog 13。資源を作る所が、作った直後に 1 行呼ぶ）。
    /// @note  大きさは ID3D12Device::GetResourceAllocationInfo（コミットした資源の割り当てに近い値）。分けはヒープの種類で決める（DEFAULT はローカル、
    ///        UPLOAD と READBACK は非ローカル。UMA のアダプターでは全部ローカル）。資源に見張り（SetPrivateDataInterface）を付け、資源が本当に消えた時
    ///        （遅延解放の後も含む）に引く。手放す側は何もしない。同じ資源に 2 回呼んでも 1 回だけ数える。nullptr は無視する。
    ///        資源を作る所を足したら、ここを呼ぶ 1 行も足す（呼ばない資源は見積もりに入らず、VRAM の窓の「差」に入る）。
    void TrackGpuMemory(ID3D12Resource* resource, GpuMemoryCategory category);

    /// @brief TrackGpuMemory で数えた資源の大きさ（バイト）。資源でない物と、数えていない資源は 0（遅延解放の列が、待っている大きさを数えるのに使う）。
    [[nodiscard]] std::uint64_t FindTrackedGpuMemoryBytes(IUnknown* object);
} // namespace Engine
