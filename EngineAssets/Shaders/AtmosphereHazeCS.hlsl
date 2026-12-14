// 霞の 3D の表（32 × 32 × 32 を 2 枚。9e2w の a③・a⑤）を書く計算シェーダー。カメラの錐台の列ごとに、手前から奥へ 1 回だけ積分して、各層までに積もった散乱の光（rgb）と
// 透過率の平均（a）を 1 枚目に、透過率（RGB）を 2 枚目に書く（読むのは a⑤ の霞のパスと透明の物。追加の問 11）。層は距離の 2 乗で並ぶ（k 番の層の奥の距離 = 最大距離 × ((k + 1) / 層の数)²）。
// カメラの向きか投影か、太陽の向きか大気の値が変わったフレームだけ流す。
#include "AtmosphereBuild.hlsli"

[numthreads(4, 4, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_atmosphereOutputWidth || id.y >= g_atmosphereOutputHeight)
    {
        return;
    }
    Texture2D<float4> transmittance = ResourceDescriptorHeap[g_atmosphereTransmittanceIndex];
    Texture2D<float4> multiScatter = ResourceDescriptorHeap[g_atmosphereMultiScatterIndex];
    RWTexture3D<float4> output = ResourceDescriptorHeap[g_atmosphereOutputIndex];
    RWTexture3D<float4> transmittanceOutput = ResourceDescriptorHeap[g_atmosphereSecondOutputIndex];
    const float2 uv = (float2(id.xy) + 0.5f) / float2((float)g_atmosphereOutputWidth, (float)g_atmosphereOutputHeight);
    const float2 clipXy = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float3 ray = normalize(mul(float4(clipXy, 1.0f, 1.0f), g_atmosphereInverseViewProjection).xyz);
    const float3 start = float3(0.0f, ATMOSPHERE_VIEW_RADIUS, 0.0f);
    float3 opticalDepth = float3(0.0f, 0.0f, 0.0f);
    float3 radiance = float3(0.0f, 0.0f, 0.0f);
    float previous = 0.0f;
    for (uint k = 0; k < g_atmosphereOutputDepth; ++k)
    {
        const float next = (float)(k + 1) / (float)g_atmosphereOutputDepth;
        const float current = next * next * ATMOSPHERE_HAZE_MAX_DISTANCE;
        const float step = current - previous;
        const float3 position = start + ray * (previous + step * 0.5f);
        const AtmosphereMedium medium = GetAtmosphereMedium(length(position));
        const float3 pathTransmittance = exp(-(opticalDepth + medium.extinction * (step * 0.5f)));
        radiance += pathTransmittance * GetAtmosphereInScatter(transmittance, multiScatter, position, ray, g_atmosphereSunDirection, medium) * step;
        opticalDepth += medium.extinction * step;
        previous = current;
        const float3 total = exp(-opticalDepth);
        output[uint3(id.xy, k)] = float4(radiance * ATMOSPHERE_SUN_ILLUMINANCE, (total.r + total.g + total.b) / 3.0f);
        transmittanceOutput[uint3(id.xy, k)] = float4(total, 1.0f);
    }
}
