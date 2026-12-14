// 体積の火: 格子の 3D テクスチャを 0 にする（作った直後と、火の持ち主が替わったとき）。
#include "FireVolumeCommon.hlsli"

[numthreads(FIRE_GROUP_SIZE, FIRE_GROUP_SIZE, FIRE_GROUP_SIZE)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= g_fireGridSize))
    {
        return;
    }
    RWTexture3D<float4> output = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_OUTPUT)];
    output[id] = float4(0.0f, 0.0f, 0.0f, 0.0f);
}
