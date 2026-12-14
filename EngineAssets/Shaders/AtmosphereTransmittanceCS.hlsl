// 大気の透過の表（256 × 64。9e2w の a③）を書く計算シェーダー。表の位置から高さと向きを戻し、大気の上端までの光学的な深さを積分して、透過率を書く。
// 大気の値が変わったフレームだけ流す（AtmosphereTables）。
#include "AtmosphereBuild.hlsli"

static const uint ATMOSPHERE_TRANSMITTANCE_STEPS = 40;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_atmosphereOutputWidth || id.y >= g_atmosphereOutputHeight)
    {
        return;
    }
    // GetAtmosphereTransmittanceUv の逆
    const float2 uv = (float2(id.xy) + 0.5f) / float2((float)g_atmosphereOutputWidth, (float)g_atmosphereOutputHeight);
    const float horizon = sqrt(ATMOSPHERE_TOP_RADIUS * ATMOSPHERE_TOP_RADIUS - ATMOSPHERE_GROUND_RADIUS * ATMOSPHERE_GROUND_RADIUS);
    const float rho = horizon * uv.y;
    const float r = sqrt(rho * rho + ATMOSPHERE_GROUND_RADIUS * ATMOSPHERE_GROUND_RADIUS);
    const float minDistance = ATMOSPHERE_TOP_RADIUS - r;
    const float maxDistance = rho + horizon;
    const float distance = minDistance + uv.x * (maxDistance - minDistance);
    const float mu = clamp((horizon * horizon - rho * rho - distance * distance) / max(2.0f * r * distance, 1e-4f), -1.0f, 1.0f);

    const float step = distance / (float)ATMOSPHERE_TRANSMITTANCE_STEPS;
    float3 opticalDepth = float3(0.0f, 0.0f, 0.0f);
    for (uint i = 0; i < ATMOSPHERE_TRANSMITTANCE_STEPS; ++i)
    {
        const float t = ((float)i + 0.5f) * step;
        const float radius = sqrt(max(r * r + 2.0f * r * mu * t + t * t, 0.0f));
        opticalDepth += GetAtmosphereMedium(radius).extinction * step;
    }
    RWTexture2D<float4> output = ResourceDescriptorHeap[g_atmosphereOutputIndex];
    output[id.xy] = float4(exp(-opticalDepth), 1.0f);
}
