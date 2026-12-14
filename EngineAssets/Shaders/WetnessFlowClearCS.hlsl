// 濡れの仕組みの頂点の水（wt2）: 表と水を空にする（初めの 1 回。WetnessFlowCommon.hlsli の順の 1 つ目）。
// 1 本の糸が、頂点 1 つ（代表・触れる数・水・渡す水・描く水）と、表の枠 1 つ（頂点の数より枠が多いので、頂点の数の外の糸は枠だけ）を空にする。
#include "WetnessFlowCommon.hlsli"

[numthreads(WETNESS_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint index = id.x;
    if (index < g_wetHashCapacity)
    {
        RWByteAddressBuffer hash = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_HASH)];
        hash.Store2(index * 8u, uint2(WETNESS_HASH_EMPTY_KEY, WETNESS_HASH_EMPTY_VERTEX));
    }
    if (index < g_wetVertexCount)
    {
        RWByteAddressBuffer representatives = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_REPRESENTATIVES)];
        RWByteAddressBuffer valences = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_VALENCES)];
        RWByteAddressBuffer water = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_WATER)];
        RWByteAddressBuffer delta = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_DELTA)];
        RWByteAddressBuffer renderWater = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_RENDER_WATER)];
        representatives.Store(index * 4u, index);
        valences.Store(index * 4u, 0u);
        water.Store(index * 4u, asuint(0.0f));
        delta.Store(index * 4u, 0u);
        renderWater.Store(index * 4u, asuint(0.0f));
    }
}
