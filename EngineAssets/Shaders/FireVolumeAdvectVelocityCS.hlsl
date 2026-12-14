// 体積の火: 速度を、速度自身で運ぶ（セミラグランジュ法）。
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
    const float3 backtrace = FireBacktraceUv(id, velocity[id].xyz);
    float3 advected = SanitizeFire(velocity.SampleLevel(g_fireLinearClamp, backtrace, 0.0f).xyz) * g_fireVelocityDamping;
    // 床を突き抜けない
    if (id.y == 0)
    {
        advected.y = max(advected.y, 0.0f);
    }
    output[id] = float4(advected, 0.0f);
}
