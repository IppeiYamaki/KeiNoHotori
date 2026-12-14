// 濡れの仕組みの頂点の水（wt2）: 頂点ごとに、同じ鍵の枠のいちばん小さい頂点の番号を代表にする（初めの 1 回。3 つ目。鍵を全部入れ終えた後に流す）。
#include "WetnessFlowCommon.hlsli"

[numthreads(WETNESS_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint vertex = id.x;
    if (vertex >= g_wetVertexCount)
    {
        return;
    }
    RWByteAddressBuffer hash = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_HASH)];
    RWByteAddressBuffer representatives = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_REPRESENTATIVES)];
    const int3 cell = QuantizeWetnessPosition(LoadWetnessSourcePosition(vertex));
    const uint key = MakeWetnessWeldKey(cell);
    uint slot = key & (g_wetHashCapacity - 1u);
    uint representative = vertex;
    for (uint probe = 0; probe < g_wetHashCapacity; ++probe)
    {
        const uint2 entry = hash.Load2(slot * 8u);
        if (entry.x == key)
        {
            // 鍵は 32 ビットなので、別の位置が同じ鍵になることがある。そのときは枠の頂点の位置を比べ、違えばまとめない（自分を代表にする）
            const uint candidate = min(entry.y, vertex);
            representative = all(QuantizeWetnessPosition(LoadWetnessSourcePosition(candidate)) == cell) ? candidate : vertex;
            break;
        }
        if (entry.x == WETNESS_HASH_EMPTY_KEY)
        {
            break;
        }
        slot = (slot + 1u) & (g_wetHashCapacity - 1u);
    }
    representatives.Store(vertex * 4u, representative);
}
