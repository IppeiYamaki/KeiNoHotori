// 体積の火: 速度から圧力の勾配を引いて、発散の無い流れにする。
#include "FireVolumeCommon.hlsli"

[numthreads(FIRE_GROUP_SIZE, FIRE_GROUP_SIZE, FIRE_GROUP_SIZE)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= g_fireGridSize))
    {
        return;
    }
    Texture3D<float4> velocity = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_VELOCITY)];
    Texture3D<float> pressure = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_PRESSURE)];
    RWTexture3D<float4> output = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_OUTPUT)];
    const int3 cell = int3(id);
    const int3 lastCell = int3(g_fireGridSize) - 1;
    const float center = pressure[cell];
    // 横と上の外の圧力は 0、床の下は同じマスの値（PressureCS と同じ決まり）
    const float right = cell.x < lastCell.x ? pressure[cell + int3(1, 0, 0)] : 0.0f;
    const float left = cell.x > 0 ? pressure[cell - int3(1, 0, 0)] : 0.0f;
    const float up = cell.y < lastCell.y ? pressure[cell + int3(0, 1, 0)] : 0.0f;
    const float down = cell.y > 0 ? pressure[cell - int3(0, 1, 0)] : center;
    const float front = cell.z < lastCell.z ? pressure[cell + int3(0, 0, 1)] : 0.0f;
    const float back = cell.z > 0 ? pressure[cell - int3(0, 0, 1)] : 0.0f;
    float3 result = velocity[id].xyz - float3(right - left, up - down, front - back) / (2.0f * g_fireCellSize);
    if (id.y == 0)
    {
        result.y = max(result.y, 0.0f);
    }
    // 薪の中は流れない（障害物。流れが薪を避ける。G3）
    if (IsFireCellInLog(id))
    {
        result = float3(0.0f, 0.0f, 0.0f);
    }
    output[id] = float4(SanitizeFire(result), 0.0f);
}
