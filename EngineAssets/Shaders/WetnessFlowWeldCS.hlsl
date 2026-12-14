// 濡れの仕組みの頂点の水（wt2）: 同じ位置（休みの姿勢の位置を格子に丸めた物）の頂点を 1 つにまとめるため、鍵を表に入れ、その枠の頂点の番号を
// いちばん小さい物にする（初めの 1 回。2 つ目）。表は開いた番地（線形の探り）。UV の継ぎ目で分かれた頂点も、同じ代表になり、水が継ぎ目を越える。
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
    const uint key = MakeWetnessWeldKey(QuantizeWetnessPosition(LoadWetnessSourcePosition(vertex)));
    uint slot = key & (g_wetHashCapacity - 1u);
    // 表は頂点の数の 2 倍以上なので、空きか同じ鍵に必ず着く（念のため、枠の数で打ち切る）
    for (uint probe = 0; probe < g_wetHashCapacity; ++probe)
    {
        uint previous;
        hash.InterlockedCompareExchange(slot * 8u, WETNESS_HASH_EMPTY_KEY, key, previous);
        if (previous == WETNESS_HASH_EMPTY_KEY || previous == key)
        {
            hash.InterlockedMin(slot * 8u + 4u, vertex);
            return;
        }
        slot = (slot + 1u) & (g_wetHashCapacity - 1u);
    }
}
