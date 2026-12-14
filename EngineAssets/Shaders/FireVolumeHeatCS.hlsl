// 体積の火: 格子の温度を 8 × 8 × 8 マスの群ごとに足す（明かりを熱から決める。火の F4 の H4）。
// 群ごとに 1 つの値を書く: x が温度の和、y・z・w が温度 × マスの中心の位置（m。火の箱の角から）の和。C++ の SumFireVolumeHeat が 1 つにまとめる。
#include "FireVolumeCommon.hlsli"

// 群の 1 辺のマスの数（C++ の kFireVolumeHeatGroupSize と同じ。FIRE_GROUP_SIZE と同じ値）
#define FIRE_HEAT_GROUP_SIZE 8
#define FIRE_HEAT_GROUP_THREADS (FIRE_HEAT_GROUP_SIZE * FIRE_HEAT_GROUP_SIZE * FIRE_HEAT_GROUP_SIZE)

groupshared float4 g_heatSums[FIRE_HEAT_GROUP_THREADS];

[numthreads(FIRE_HEAT_GROUP_SIZE, FIRE_HEAT_GROUP_SIZE, FIRE_HEAT_GROUP_SIZE)]
void main(uint3 id : SV_DispatchThreadID, uint3 groupId : SV_GroupID, uint threadIndex : SV_GroupIndex)
{
    Texture3D<float4> scalars = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_SCALARS)];
    RWStructuredBuffer<float4> output = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_OUTPUT)];

    float4 value = float4(0.0f, 0.0f, 0.0f, 0.0f);
    if (all(id < g_fireGridSize))
    {
        const float temperature = max(scalars[id].x, 0.0f);
        const float3 position = (float3(id) + 0.5f) * g_fireCellSize;
        value = float4(temperature, temperature * position);
    }
    g_heatSums[threadIndex] = value;
    GroupMemoryBarrierWithGroupSync();
    // 半分ずつ足して 1 つにする
    [unroll]
    for (uint stride = FIRE_HEAT_GROUP_THREADS / 2; stride > 0; stride /= 2)
    {
        if (threadIndex < stride)
        {
            g_heatSums[threadIndex] += g_heatSums[threadIndex + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (threadIndex == 0)
    {
        const uint3 groupCount = g_fireGridSize / FIRE_HEAT_GROUP_SIZE;
        const uint groupIndex = (groupId.z * groupCount.y + groupId.y) * groupCount.x + groupId.x;
        output[groupIndex] = g_heatSums[0];
    }
}
