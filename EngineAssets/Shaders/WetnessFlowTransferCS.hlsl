// 濡れの仕組みの頂点の水（wt2）: 三角形ごとに、3 本の辺の高い方の代表から低い方の代表へ水を渡す（毎フレームの 2 つ目）。渡す量は
// 「高い方の水 × 流れの速さ × 時間 × 傾き（高さの差 / 辺の長さ）/（2 × 高い方の触れる三角形の数）」。1 つの代表が 1 つの三角形から渡すのは 2 本の辺まで
// なので、触れる三角形の全部から合わせても、持っている水 × 流れの速さ × 時間（0.5 まで）を超えない（渡すだけでは増えも減りもしない。受けた頂点が 1 を
// 超えた分は、WetnessFlowApplyCS が捨てる = 流れ落ちた水。wt4 の滴の元）。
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
    RWByteAddressBuffer positions = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_POSITIONS)];
    RWByteAddressBuffer valences = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_VALENCES)];
    RWByteAddressBuffer water = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_WATER)];
    RWByteAddressBuffer delta = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_DELTA)];
    const uint3 corners = LoadWetnessTriangle(triangleIndex);
    uint3 reps;
    float3 heights;
    float3 points[3];
    [unroll]
    for (uint i = 0; i < 3; ++i)
    {
        reps[i] = representatives.Load(corners[i] * 4u);
        points[i] = asfloat(positions.Load3(reps[i] * 32u));
        heights[i] = points[i].y;
    }
    const float limitedStep = min(saturate(g_wetFlowRate * g_wetDeltaTime), 0.5f);
    [unroll]
    for (uint edge = 0; edge < 3; ++edge)
    {
        const uint a = edge;
        const uint b = (edge + 1u) % 3u;
        if (reps[a] == reps[b])
        {
            continue;
        }
        // 高い方 → 低い方
        const uint high = heights[a] >= heights[b] ? a : b;
        const uint low = high == a ? b : a;
        const float rise = heights[high] - heights[low];
        const float edgeLength = length(points[high] - points[low]);
        if (rise <= 0.0f || edgeLength <= 0.0f)
        {
            continue;
        }
        const float highWater = asfloat(water.Load(reps[high] * 4u));
        const uint valence = max(valences.Load(reps[high] * 4u), 1u);
        const float amount = highWater * limitedStep * saturate(rise / edgeLength) / (2.0f * (float)valence);
        const int fixedAmount = (int)(amount * WETNESS_FIXED_SCALE);
        if (fixedAmount > 0)
        {
            delta.InterlockedAdd(reps[high] * 4u, (uint)(-fixedAmount));
            delta.InterlockedAdd(reps[low] * 4u, (uint)fixedAmount);
        }
    }
}
