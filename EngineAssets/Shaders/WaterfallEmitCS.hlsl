// 滝つぼのしぶきと霧を GPU の粒の土台に生む（WaterfallParticlePass。9 の段の 9e2w の c⑤）。1 つの線が 1 つの候補。候補は滝の順に、その滝のしぶき、
// その滝の霧と並ぶ（g_wfValues の zw が、それぞれの終わりの番号。asuint）。
// しぶき: 当たる線の上から、上と前へ跳ね上げる（速さは、滝つぼに着く速さの平方根と量で決める）。命は、空気の抵抗の無い時の「滝つぼの水面の高さに戻る秒」の 9 割
// （進め方の抵抗で少し早く戻るので、水面の下へもぐる前に消える）。
// 霧: 当たる線の少し前の、水面の少し上から、ゆっくり上と前へ流す。
// 生む前に空きの数を読み、g_wfMinFree を切っていれば生まない（土台の「生めなかった数」を増やさない。滴の枠を残す）。当たりの列には書かない。
#include "ComputeCommon.hlsli"
#include "GpuParticles.hlsli"

static const uint WATERFALL_EMIT_SLOT_PARTICLES = 0; // 粒の列（UAV）
static const uint WATERFALL_EMIT_SLOT_FREE_LIST = 1; // 空きの列（UAV）
static const uint WATERFALL_EMIT_SLOT_HITS = 2;      // 当たりの列（UAV。頭の空きの数を読む）

static const uint WATERFALL_EMIT_GROUP_SIZE = 64; // 1 群の数（C++ の kGroupSize と同じ）
static const uint WATERFALL_EMIT_MAX = 8;         // 滝の数の上限（C++ の WaterfallParticlePass::kMaxWaterfalls と同じ）
static const float WATERFALL_EMIT_GRAVITY = 9.8f; // 重力（m/秒²。GpuParticleUpdateCS と同じ）

cbuffer WaterfallEmitBuffer : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    uint g_wfSeed;           // 乱数の種（フレームごとに変わる）
    uint g_wfWaterfallCount; // 滝の数
    uint g_wfCandidateCount; // 候補の数（全部の滝の合計）
    uint g_wfMinFree;        // 生むのに要る空きの数
    float4 g_wfImpacts[WATERFALL_EMIT_MAX];    // 当たる線の真ん中の xyz（y は滝つぼの水面）、片側の幅
    float4 g_wfDirections[WATERFALL_EMIT_MAX]; // 線の向きの x と z、落ちる向きの x と z
    float4 g_wfValues[WATERFALL_EMIT_MAX];     // 量、着く時の速さ（m/秒）、しぶきの終わりの番号（asuint）、霧の終わりの番号（asuint）
};

// 32 ビットの乱数（PCG の 1 段）
uint HashWaterfall(uint value)
{
    const uint state = value * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// 0〜1 の乱数（種を進める）
float NextWaterfallRandom(inout uint seed)
{
    seed = HashWaterfall(seed);
    return (float)(seed >> 8) * (1.0f / 16777216.0f);
}

[numthreads(WATERFALL_EMIT_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint index = id.x;
    if (index >= g_wfCandidateCount)
    {
        return;
    }
    RWByteAddressBuffer hits = ResourceDescriptorHeap[GetComputeIndex(WATERFALL_EMIT_SLOT_HITS)];
    // 空きが少なければ生まない（読んでから取るまでに数が動いても、余白が吸う）
    if ((int)hits.Load(GPU_PARTICLE_HITS_FREE_COUNT) < (int)g_wfMinFree)
    {
        return;
    }
    // この候補の滝と種類
    uint waterfall = 0;
    [loop]
    for (; waterfall + 1u < g_wfWaterfallCount; ++waterfall)
    {
        if (index < asuint(g_wfValues[waterfall].w))
        {
            break;
        }
    }
    const float4 impact = g_wfImpacts[waterfall];
    const float4 directions = g_wfDirections[waterfall];
    const float4 values = g_wfValues[waterfall];
    const bool isSpray = index < asuint(values.z);
    const float3 across = float3(directions.x, 0.0f, directions.y);
    const float3 forward = float3(directions.z, 0.0f, directions.w);
    uint seed = HashWaterfall(index * 7919u + g_wfSeed * 104729u);
    RWByteAddressBuffer particles = ResourceDescriptorHeap[GetComputeIndex(WATERFALL_EMIT_SLOT_PARTICLES)];
    RWByteAddressBuffer freeList = ResourceDescriptorHeap[GetComputeIndex(WATERFALL_EMIT_SLOT_FREE_LIST)];
    const float amount = values.x;
    // 跳ねる強さ: 落差 18 m（着く速さ約 19 m/秒）でほぼ 1
    const float strength = clamp(sqrt(max(values.y, 0.0f)) * 0.25f, 0.4f, 1.6f) * (0.6f + 0.4f * amount);
    const float along = (NextWaterfallRandom(seed) * 2.0f - 1.0f) * impact.w;
    if (isSpray)
    {
        const float3 position = impact.xyz + across * along + forward * (NextWaterfallRandom(seed) * 0.8f - 0.3f) + float3(0.0f, 0.05f, 0.0f);
        const float up = (2.0f + NextWaterfallRandom(seed) * 4.0f) * strength;
        const float3 velocity = float3(0.0f, up, 0.0f) + forward * ((NextWaterfallRandom(seed) * 4.0f - 1.0f) * strength) +
                                across * ((NextWaterfallRandom(seed) - 0.5f) * 2.0f * strength);
        const float life = max(2.0f * up / WATERFALL_EMIT_GRAVITY * 0.9f, 0.1f);
        EmitGpuParticle(particles, freeList, hits, position, velocity, life, GPU_PARTICLE_KIND_WATERFALL_SPRAY);
        return;
    }
    const float3 position = impact.xyz + across * (along * 1.1f) + forward * (NextWaterfallRandom(seed) * 2.0f - 0.5f) + float3(0.0f, 0.2f + NextWaterfallRandom(seed), 0.0f);
    const float3 velocity = float3(0.0f, 0.4f + NextWaterfallRandom(seed) * 0.8f, 0.0f) + forward * ((0.6f + NextWaterfallRandom(seed) * 1.4f) * strength) +
                            across * ((NextWaterfallRandom(seed) - 0.5f) * 0.6f);
    const float life = 2.5f + NextWaterfallRandom(seed) * 1.5f;
    EmitGpuParticle(particles, freeList, hits, position, velocity, life, GPU_PARTICLE_KIND_WATERFALL_MIST);
}
