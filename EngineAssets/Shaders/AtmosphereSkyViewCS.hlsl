// 空の見え方の表（192 × 108。9e2w の a③）を書く計算シェーダー。決まった高さの視点から、表の行と列の向きへ大気を積分して、空と地面の明るさを書く
// （太陽の円は入れない。露出は読む側が掛ける）。表は太陽との方位の差で持つので、太陽の高さか視点の高さか大気の値が変わったフレームだけ流す。
#include "AtmosphereBuild.hlsli"

static const uint ATMOSPHERE_SKY_VIEW_STEPS = 32;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_atmosphereOutputWidth || id.y >= g_atmosphereOutputHeight)
    {
        return;
    }
    Texture2D<float4> transmittance = ResourceDescriptorHeap[g_atmosphereTransmittanceIndex];
    Texture2D<float4> multiScatter = ResourceDescriptorHeap[g_atmosphereMultiScatterIndex];
    const float2 uv = (float2(id.xy) + 0.5f) / float2((float)g_atmosphereOutputWidth, (float)g_atmosphereOutputHeight);
    const float viewRadius = ATMOSPHERE_VIEW_RADIUS;
    const float3 start = float3(0.0f, viewRadius, 0.0f);
    // GetAtmosphereSkyViewUv の逆（太陽を方位 0 に置く）
    const float azimuth = uv.x * uv.x * ATMOSPHERE_PI;
    const float horizon = -acos(saturate(ATMOSPHERE_GROUND_RADIUS / viewRadius));
    float latitude;
    if (uv.y >= 0.5f)
    {
        const float s = (uv.y - 0.5f) * 2.0f;
        latitude = horizon + s * s * (ATMOSPHERE_PI * 0.5f - horizon);
    }
    else
    {
        const float s = (0.5f - uv.y) * 2.0f;
        latitude = horizon - s * s * (horizon + ATMOSPHERE_PI * 0.5f);
    }
    const float3 ray = float3(cos(latitude) * cos(azimuth), sin(latitude), cos(latitude) * sin(azimuth));
    const float sunHeight = clamp(g_atmosphereSunDirection.y, -1.0f, 1.0f);
    const float3 sunDirection = float3(sqrt(saturate(1.0f - sunHeight * sunHeight)), sunHeight, 0.0f);

    const bool hitsGround = IsAtmosphereRayHittingGround(viewRadius, ray.y);
    const float rayLength = hitsGround ? GetAtmosphereDistanceToGround(viewRadius, ray.y) : GetAtmosphereDistanceToTop(viewRadius, ray.y);
    float3 opticalDepth = float3(0.0f, 0.0f, 0.0f);
    float3 radiance = float3(0.0f, 0.0f, 0.0f);
    float previous = 0.0f;
    for (uint i = 0; i < ATMOSPHERE_SKY_VIEW_STEPS; ++i)
    {
        // 点は距離の 2 乗で並べる（密度の高い視点の近くに集める）
        const float next = (float)(i + 1) / (float)ATMOSPHERE_SKY_VIEW_STEPS;
        const float current = next * next * rayLength;
        const float step = current - previous;
        const float3 position = start + ray * (previous + step * 0.5f);
        const AtmosphereMedium medium = GetAtmosphereMedium(length(position));
        const float3 pathTransmittance = exp(-(opticalDepth + medium.extinction * (step * 0.5f)));
        radiance += pathTransmittance * GetAtmosphereInScatter(transmittance, multiScatter, position, ray, sunDirection, medium) * step;
        opticalDepth += medium.extinction * step;
        previous = current;
    }
    if (hitsGround)
    {
        // 地面で返る太陽の光（ランバート）
        const float3 ground = start + ray * rayLength;
        const float muGround = dot(normalize(ground), sunDirection);
        radiance += exp(-opticalDepth) * ReadAtmosphereSunTransmittance(transmittance, ATMOSPHERE_GROUND_RADIUS, muGround) * saturate(muGround) * g_atmosphereGroundAlbedo / ATMOSPHERE_PI;
    }
    RWTexture2D<float4> output = ResourceDescriptorHeap[g_atmosphereOutputIndex];
    output[id.xy] = float4(radiance * ATMOSPHERE_SUN_ILLUMINANCE, 1.0f);
}
