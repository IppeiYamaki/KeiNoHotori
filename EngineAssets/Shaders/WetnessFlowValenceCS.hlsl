// 濡れの仕組みの頂点の水（wt2）: 三角形ごとに、3 つの代表の「触れる三角形の数」を 1 つずつ増やす（初めの 1 回。4 つ目）。渡す水を、この数で割る
// （1 つの代表が、触れる三角形の全部から合わせて、持っている水より多く渡さない）。
#include "WetnessFlowCommon.hlsli"

[numthreads(WETNESS_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint triangleIndex = id.x;
    if (triangleIndex * 3u >= g_wetIndexCount)
    {
        return;
    }
    RWByteAddressBuffer representatives = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_REPRESENTATIVES)];
    RWByteAddressBuffer valences = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_VALENCES)];
    const uint3 corners = LoadWetnessTriangle(triangleIndex);
    [unroll]
    for (uint i = 0; i < 3; ++i)
    {
        valences.InterlockedAdd(representatives.Load(corners[i] * 4u) * 4u, 1u);
    }
}
