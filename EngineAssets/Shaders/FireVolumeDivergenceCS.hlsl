// 体積の火: 速度の発散を求める（燃えている所は、膨らむ分を引く）。
#include "FireVolumeCommon.hlsli"

[numthreads(FIRE_GROUP_SIZE, FIRE_GROUP_SIZE, FIRE_GROUP_SIZE)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= g_fireGridSize))
    {
        return;
    }
    Texture3D<float4> velocity = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_VELOCITY)];
    Texture3D<float4> scalars = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_SCALARS)];
    RWTexture3D<float> output = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_OUTPUT)];
    const int3 cell = int3(id);
    const float right = velocity[ClampFireCell(cell + int3(1, 0, 0))].x;
    const float left = velocity[ClampFireCell(cell - int3(1, 0, 0))].x;
    const float up = velocity[ClampFireCell(cell + int3(0, 1, 0))].y;
    // 床は通さない（床の下の速度は、反対の向き）
    const float down = id.y == 0 ? -velocity[id].y : velocity[cell - int3(0, 1, 0)].y;
    const float front = velocity[ClampFireCell(cell + int3(0, 0, 1))].z;
    const float back = velocity[ClampFireCell(cell - int3(0, 0, 1))].z;
    const float divergence = (right - left + up - down + front - back) / (2.0f * g_fireCellSize);
    const float expansion = g_fireExpansion * scalars[id].y * g_fireBurnRate;
    const float result = divergence - expansion;
    output[id] = (result == result && abs(result) < 1.0e4f) ? result : 0.0f;
}
