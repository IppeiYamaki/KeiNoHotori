// 体積の火: 速度の渦（回転）を求める（中心差分）。
#include "FireVolumeCommon.hlsli"

[numthreads(FIRE_GROUP_SIZE, FIRE_GROUP_SIZE, FIRE_GROUP_SIZE)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= g_fireGridSize))
    {
        return;
    }
    Texture3D<float4> velocity = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_VELOCITY)];
    RWTexture3D<float4> output = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_OUTPUT)];
    const int3 cell = int3(id);
    const float3 left = velocity[ClampFireCell(cell - int3(1, 0, 0))].xyz;
    const float3 right = velocity[ClampFireCell(cell + int3(1, 0, 0))].xyz;
    const float3 down = velocity[ClampFireCell(cell - int3(0, 1, 0))].xyz;
    const float3 up = velocity[ClampFireCell(cell + int3(0, 1, 0))].xyz;
    const float3 back = velocity[ClampFireCell(cell - int3(0, 0, 1))].xyz;
    const float3 front = velocity[ClampFireCell(cell + int3(0, 0, 1))].xyz;
    const float3 curl = float3((up.z - down.z) - (front.y - back.y), (front.x - back.x) - (right.z - left.z), (right.y - left.y) - (up.x - down.x)) / (2.0f * g_fireCellSize);
    output[id] = float4(SanitizeFire(curl), 0.0f);
}
