// 濡れの仕組みの頂点の水（wt2）: 代表ごとに、渡された水を足し、雨（上を向くほど多い）・浸かる（水面より下）・濡らす箱・しぶきで濡らし、濡らす物が
// 無ければ乾かす（毎フレームの 3 つ目。Wetness の Component の式と同じ形）。渡す水は 0 に戻す。代表でない頂点は何もしない。
// 1 を超えて溢れた水は、下の縁の代表（法線が下を向く）なら滴の溜まりに足し、滴 1 つ分を超えたら GPU の粒の列に滴を生む（頂点の速さを受け継ぐ。wt4）。
// ほかの代表の溢れた水は捨てる（流れ落ちた水）。
#include "WetnessFlowCommon.hlsli"
#include "GpuParticles.hlsli"

[numthreads(WETNESS_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint vertex = id.x;
    if (vertex >= g_wetVertexCount)
    {
        return;
    }
    RWByteAddressBuffer representatives = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_REPRESENTATIVES)];
    if (representatives.Load(vertex * 4u) != vertex)
    {
        return;
    }
    RWByteAddressBuffer positions = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_POSITIONS)];
    RWByteAddressBuffer water = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_WATER)];
    RWByteAddressBuffer delta = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_DELTA)];
    const float3 position = asfloat(positions.Load3(vertex * 32u));
    const float3 normal = asfloat(positions.Load3(vertex * 32u + 16u));
    float value = asfloat(water.Load(vertex * 4u)) + (float)(int)delta.Load(vertex * 4u) / WETNESS_FIXED_SCALE;
    delta.Store(vertex * 4u, 0u);
    // 濡らす物（毎秒）。雨は上を向く面ほど多い（真横は半分、下向きは 0。法線の y を 0〜1 に）
    float gain = g_wetRainRate * saturate(normal.y * 0.5f + 0.5f) + g_wetVolumeRate;
    if (position.y < g_wetWaterHeight)
    {
        gain += g_wetImmersionRate;
    }
    value += gain > 0.0f ? gain * g_wetDeltaTime : -g_wetDryRate * g_wetDeltaTime;
    // しぶき（その場で 1 回足す。半径の中の代表だけ）
    for (uint i = 0; i < min(g_wetSplashCount, WETNESS_MAX_SPLASHES); ++i)
    {
        const float4 splash = g_wetSplashes[i];
        if (distance(position, splash.xyz) <= splash.w)
        {
            value += g_wetSplashAmounts[i];
        }
    }
    water.Store(vertex * 4u, asuint(saturate(value)));
    // 下の縁の滴（wt4）
    if (g_wetCanDrip != 0u && normal.y < WETNESS_DRIP_NORMAL_Y)
    {
        RWByteAddressBuffer velocities = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_VELOCITIES)];
        float stored = asfloat(velocities.Load(vertex * 16u + 12u)) + max(value - 1.0f, 0.0f);
        if (stored >= WETNESS_DRIP_WATER)
        {
            RWByteAddressBuffer particles = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_PARTICLES)];
            RWByteAddressBuffer freeList = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_PARTICLE_FREE)];
            RWByteAddressBuffer hits = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_PARTICLE_HITS)];
            const float3 velocity = asfloat(velocities.Load3(vertex * 16u));
            // 生めなければ、溜まりを滴 1 つ分で止めておく（空きができたら生む）
            stored = EmitGpuParticle(particles, freeList, hits, position + normal * WETNESS_DRIP_OFFSET, velocity, WETNESS_DRIP_LIFE,
                                     GPU_PARTICLE_KIND_WATER_DRIP)
                         ? stored - WETNESS_DRIP_WATER
                         : WETNESS_DRIP_WATER;
        }
        velocities.Store(vertex * 16u + 12u, asuint(stored));
    }
}
