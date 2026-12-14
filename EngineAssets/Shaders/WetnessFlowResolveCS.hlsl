// 濡れの仕組みの頂点の水（wt2）: 頂点ごとに、代表の水を描く水へ写す（毎フレームの 4 つ目。継ぎ目で分かれた頂点も同じ値になる）。
#include "WetnessFlowCommon.hlsli"

[numthreads(WETNESS_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint vertex = id.x;
    if (vertex >= g_wetVertexCount)
    {
        return;
    }
    RWByteAddressBuffer representatives = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_REPRESENTATIVES)];
    RWByteAddressBuffer water = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_WATER)];
    RWByteAddressBuffer renderWater = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_RENDER_WATER)];
    renderWater.Store(vertex * 4u, water.Load(representatives.Load(vertex * 4u) * 4u));
}
