// 体積の火: 速度に、浮力・渦の強調・風を足す。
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
    Texture3D<float4> curlField = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_CURL)];
    RWTexture3D<float4> output = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_OUTPUT)];

    const int3 cell = int3(id);
    const float3 curl = curlField[id].xyz;
    // 渦の強さの勾配（強い渦のほうを向く）
    const float3 gradient = float3(
        length(curlField[ClampFireCell(cell + int3(1, 0, 0))].xyz) - length(curlField[ClampFireCell(cell - int3(1, 0, 0))].xyz),
        length(curlField[ClampFireCell(cell + int3(0, 1, 0))].xyz) - length(curlField[ClampFireCell(cell - int3(0, 1, 0))].xyz),
        length(curlField[ClampFireCell(cell + int3(0, 0, 1))].xyz) - length(curlField[ClampFireCell(cell - int3(0, 0, 1))].xyz));
    const float gradientLength = length(gradient);
    const float3 toVortex = gradientLength > 1.0e-4f ? gradient / gradientLength : float3(0.0f, 0.0f, 0.0f);
    const float3 confinement = g_fireVorticity * g_fireCellSize * cross(toVortex, curl);

    const float3 state = scalars[id].xyz;
    const float lift = g_fireBuoyancy * state.x - 0.5f * state.z; // 熱は昇り、煙の重さで少し戻る
    float3 result = velocity[id].xyz + (confinement + float3(0.0f, lift, 0.0f)) * g_fireDeltaTime;
    // 風: 水平の速度を、風の速さへ近づける
    const float windBlend = saturate(1.5f * g_fireDeltaTime);
    result.xz += (g_fireWind.xz - result.xz) * windBlend;
    output[id] = float4(SanitizeFire(result), 0.0f);
}
