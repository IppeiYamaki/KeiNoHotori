// 体積の火: 温度・燃料・煙を速度で運び、燃料を足して燃やし、冷ます。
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
    RWTexture3D<float4> output = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_OUTPUT)];

    const float3 backtrace = FireBacktraceUv(id, velocity[id].xyz);
    const float3 previous = SanitizeFire(scalars.SampleLevel(g_fireLinearClamp, backtrace, 0.0f).xyz);
    float temperature = previous.x;
    float fuel = previous.y;
    float smoke = previous.z;

    const float3 position = (float3(id) + 0.5f) * g_fireCellSize;
    if (g_fireLogCount > 0)
    {
        // 薪の中は何も無い（障害物。G3）
        const float logDistance = FireLogDistance(position);
        if (logDistance < 0.0f)
        {
            output[id] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            return;
        }
        // 燃料の出どころ: 薪の表の帯。時間で上へ流れる 3D のノイズのむらで、炎が舌に分かれて千切れる（G4）
        const float band = saturate(1.0f - logDistance / g_fireFuelShell);
        const float3 noisePosition = position * g_fireNoiseScale - float3(0.0f, g_fireTime * g_fireNoiseSpeed * g_fireNoiseScale, 0.0f);
        const float noise = ValueNoiseFire(noisePosition) * 0.65f + ValueNoiseFire(noisePosition * 2.3f + 17.0f) * 0.35f;
        const float patch = saturate(noise * 2.2f - 0.6f);
        fuel += band * patch * g_fireFuelRate * g_fireDeltaTime;
    }
    else
    {
        // 燃料の出どころ（薪の無いとき。F1 の形）: 楕円の中に、時間で揺れるむらを付けて足す
        const float3 offset = (position - g_fireSourceCenter) / g_fireSourceRadius;
        const float mask = saturate(1.0f - dot(offset, offset));
        const float flicker = 0.6f + 0.4f * sin(position.x * 37.0f + g_fireTime * 5.0f) * sin(position.z * 41.0f - g_fireTime * 7.0f);
        fuel += mask * flicker * g_fireFuelRate * g_fireDeltaTime;
    }

    // 燃焼: 燃料の一部が、熱と煙に変わる
    const float burned = fuel * (1.0f - exp(-g_fireBurnRate * g_fireDeltaTime));
    fuel -= burned;
    temperature += burned * g_fireHeatRelease;
    smoke += burned * g_fireSmokeYield;

    // 熱いほど速く冷める。煙はゆっくり薄れる
    temperature /= 1.0f + g_fireCooling * temperature * g_fireDeltaTime;
    smoke *= exp(-0.35f * g_fireDeltaTime);

    output[id] = float4(saturate(temperature / 4.0f) * 4.0f, saturate(fuel / 4.0f) * 4.0f, saturate(smoke / 4.0f) * 4.0f, 0.0f);
}
