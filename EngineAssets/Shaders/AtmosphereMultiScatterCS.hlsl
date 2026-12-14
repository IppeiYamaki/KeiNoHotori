// 大気の多重散乱の表（32 × 32。9e2w の a③）を書く計算シェーダー。高さと太陽の高さごとに、球の上の向きで 2 回目の散乱の光（L2）と、散乱が次の散乱へ
// 渡す割合（f）を積分し、等比級数の和 L2 / (1 − f) を書く（Hillaire 2020 の考え方。向きによらない位相とみなす）。大気の値が変わったフレームだけ流す。
#include "AtmosphereBuild.hlsli"

static const uint ATMOSPHERE_MULTI_SCATTER_DIRECTIONS = 64;
static const uint ATMOSPHERE_MULTI_SCATTER_STEPS = 20;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_atmosphereOutputWidth || id.y >= g_atmosphereOutputHeight)
    {
        return;
    }
    Texture2D<float4> transmittance = ResourceDescriptorHeap[g_atmosphereTransmittanceIndex];
    const float2 uv = (float2(id.xy) + 0.5f) / float2((float)g_atmosphereOutputWidth, (float)g_atmosphereOutputHeight);
    const float muSun = uv.x * 2.0f - 1.0f;
    const float startRadius = ATMOSPHERE_GROUND_RADIUS + uv.y * (ATMOSPHERE_TOP_RADIUS - ATMOSPHERE_GROUND_RADIUS);
    const float3 start = float3(0.0f, startRadius, 0.0f);
    const float3 sunDirection = float3(sqrt(saturate(1.0f - muSun * muSun)), muSun, 0.0f);
    const float isotropicPhase = 1.0f / (4.0f * ATMOSPHERE_PI);

    float3 secondOrder = float3(0.0f, 0.0f, 0.0f);
    float3 transfer = float3(0.0f, 0.0f, 0.0f);
    for (uint d = 0; d < ATMOSPHERE_MULTI_SCATTER_DIRECTIONS; ++d)
    {
        // 球の上のほぼ一様な向き（黄金角の螺旋）
        const float y = 1.0f - (2.0f * (float)d + 1.0f) / (float)ATMOSPHERE_MULTI_SCATTER_DIRECTIONS;
        const float ringRadius = sqrt(saturate(1.0f - y * y));
        const float phi = 2.39996323f * (float)d;
        const float3 ray = float3(ringRadius * cos(phi), y, ringRadius * sin(phi));
        const bool hitsGround = IsAtmosphereRayHittingGround(startRadius, y);
        const float rayLength = hitsGround ? GetAtmosphereDistanceToGround(startRadius, y) : GetAtmosphereDistanceToTop(startRadius, y);
        const float step = rayLength / (float)ATMOSPHERE_MULTI_SCATTER_STEPS;
        float3 opticalDepth = float3(0.0f, 0.0f, 0.0f);
        float3 radiance = float3(0.0f, 0.0f, 0.0f);
        float3 transferred = float3(0.0f, 0.0f, 0.0f);
        for (uint i = 0; i < ATMOSPHERE_MULTI_SCATTER_STEPS; ++i)
        {
            const float3 position = start + ray * (((float)i + 0.5f) * step);
            const float radius = length(position);
            const AtmosphereMedium medium = GetAtmosphereMedium(radius);
            const float3 halfDepth = opticalDepth + medium.extinction * (step * 0.5f);
            const float3 pathTransmittance = exp(-halfDepth);
            const float3 sunTransmittance = ReadAtmosphereSunTransmittance(transmittance, radius, dot(position, sunDirection) / radius);
            radiance += pathTransmittance * medium.scattering * sunTransmittance * isotropicPhase * step;
            transferred += pathTransmittance * medium.scattering * step;
            opticalDepth += medium.extinction * step;
        }
        if (hitsGround)
        {
            // 地面で返る太陽の光（ランバート）
            const float3 ground = start + ray * rayLength;
            const float3 normal = normalize(ground);
            const float muGround = dot(normal, sunDirection);
            radiance += exp(-opticalDepth) * ReadAtmosphereSunTransmittance(transmittance, ATMOSPHERE_GROUND_RADIUS, muGround) * saturate(muGround) * g_atmosphereGroundAlbedo / ATMOSPHERE_PI;
        }
        secondOrder += radiance;
        transfer += transferred * isotropicPhase;
    }
    // 向きの平均が、一様な位相で球の全体を積分した値になる（radiance は位相を掛けてあり、transfer は 4π の平均なので向きの数と 4π を合わせる）
    secondOrder /= (float)ATMOSPHERE_MULTI_SCATTER_DIRECTIONS;
    transfer *= 4.0f * ATMOSPHERE_PI / (float)ATMOSPHERE_MULTI_SCATTER_DIRECTIONS;
    RWTexture2D<float4> output = ResourceDescriptorHeap[g_atmosphereOutputIndex];
    output[id.xy] = float4(secondOrder / max(1.0f - transfer, 1e-3f), 1.0f);
}
