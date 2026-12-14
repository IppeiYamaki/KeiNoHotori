// 体積の火: GPU の火の粉を進める（火の F4 の H5）。1 粒 = 1 スレッド。
// 消えている粒は、薪の表の近くの熱い所に、決まった割合で生まれる（薪の無い火（燃料の楕円）では生まれない）。生きている粒は、格子の速度へ寄せながら運ばれ（流れに沿って舞い上がる）、
// 時間が経つと消える。箱の外へ出た粒は、最後の速度のまま減速して昇る。位置は火の箱の角からの m（描く VS がワールドへ移す）。
#include "FireVolumeCommon.hlsli"

// 1 つの群のスレッドの数（C++ の kSparkGroupSize と同じ）
#define FIRE_SPARK_GROUP_SIZE 64

static const uint FIRE_SLOT_SPARKS = 7; // 火の粉（RWStructuredBuffer<FireSpark>。C++ の kSlotSparks と同じ）
static const uint FIRE_SLOT_SPARK_COUNT = 8; // 粒の数（資源の番号ではなく値。上の 1 ビットが立っていれば、全部の粒を消す）
static const uint FIRE_SPARK_RESET_BIT = 0x80000000u;

struct FireSpark
{
    float4 PositionLife; // xyz 位置（m。火の箱の角から）、w 残りの時間（秒。0 以下は消えている）
    float4 VelocitySeed; // xyz 速度（m/秒）、w 生まれた時の残りの時間（明るさの減り方に使う）
};

// 32 ビットの値を混ぜる（PCG の 1 段）
uint HashSpark(uint value)
{
    uint state = value * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// 0〜1 の乱れ
float RandomSpark(inout uint seed)
{
    seed = HashSpark(seed);
    return float(seed & 0x00FFFFFFu) / 16777216.0f;
}

[numthreads(FIRE_SPARK_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint countValue = GetComputeIndex(FIRE_SLOT_SPARK_COUNT);
    const uint count = countValue & ~FIRE_SPARK_RESET_BIT;
    if (id.x >= count)
    {
        return;
    }
    RWStructuredBuffer<FireSpark> sparks = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_SPARKS)];
    if ((countValue & FIRE_SPARK_RESET_BIT) != 0)
    {
        // 持ち主が替わった: 全部の粒を消す
        FireSpark empty;
        empty.PositionLife = float4(0.0f, 0.0f, 0.0f, 0.0f);
        empty.VelocitySeed = float4(0.0f, 0.0f, 0.0f, 0.0f);
        sparks[id.x] = empty;
        return;
    }
    Texture3D<float4> velocity = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_VELOCITY)];
    Texture3D<float4> scalars = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_SCALARS)];
    FireSpark spark = sparks[id.x];
    const float dt = g_fireDeltaTime;
    const float3 boxSize = float3(g_fireGridSize) * g_fireCellSize;
    uint seed = id.x * 9781u + asuint(g_fireTime) * 6271u;

    if (spark.PositionLife.w <= 0.0f)
    {
        // 生まれる: 1 秒に約 0.12 の割合（粒が 384 なら 1 秒に約 45 粒の空きが埋まる）。薪の表の近くの熱い所だけ（薪が無ければ生まれない）
        if (RandomSpark(seed) > 0.12f * dt || g_fireLogCount == 0)
        {
            sparks[id.x] = spark;
            return;
        }
        const uint logIndex = min((uint)(RandomSpark(seed) * g_fireLogCount), g_fireLogCount - 1);
        const float3 a = g_fireLogStart[logIndex].xyz;
        const float3 b = g_fireLogEnd[logIndex].xyz;
        const float radius = g_fireLogStart[logIndex].w;
        const float3 onAxis = lerp(a, b, RandomSpark(seed));
        const float3 offset = normalize(float3(RandomSpark(seed) - 0.5f, RandomSpark(seed) * 0.5f + 0.25f, RandomSpark(seed) - 0.5f));
        const float3 position = onAxis + offset * (radius + g_fireCellSize * 2.0f);
        const float temperature = scalars.SampleLevel(g_fireLinearClamp, position / boxSize, 0.0f).x;
        if (temperature < 0.6f)
        {
            sparks[id.x] = spark;
            return;
        }
        const float life = 1.2f + 1.6f * RandomSpark(seed);
        spark.PositionLife = float4(position, life);
        spark.VelocitySeed = float4(float3(RandomSpark(seed) - 0.5f, 1.0f + RandomSpark(seed), RandomSpark(seed) - 0.5f) * 0.6f, life);
        sparks[id.x] = spark;
        return;
    }

    float3 position = spark.PositionLife.xyz;
    float3 speed = spark.VelocitySeed.xyz;
    const float3 uvw = position / boxSize;
    if (all(uvw >= 0.0f) && all(uvw <= 1.0f))
    {
        // 格子の中: 流れの速度へ寄せる（軽い粒なので、流れに沿ってすぐ向きを変える）。小さな揺らぎで、まっすぐ並ばないようにする
        const float3 flow = velocity.SampleLevel(g_fireLinearClamp, uvw, 0.0f).xyz;
        const float3 jitter = float3(RandomSpark(seed) - 0.5f, 0.0f, RandomSpark(seed) - 0.5f) * 0.8f;
        speed = lerp(speed, flow + jitter, 1.0f - exp(-4.0f * dt));
    }
    else
    {
        // 格子の外: 風に流され、ゆっくり減速して昇る
        speed = lerp(speed, g_fireWind + float3(0.0f, 0.3f, 0.0f), 1.0f - exp(-0.8f * dt));
    }
    speed.y -= 0.4f * dt; // 重さで少しだけ落ちる
    position += speed * dt;
    spark.PositionLife = float4(position, spark.PositionLife.w - dt);
    spark.VelocitySeed.xyz = SanitizeFire(speed);
    // 地面より下と、壊れた値は消す
    if (position.y < 0.0f || any(position != position))
    {
        spark.PositionLife.w = 0.0f;
    }
    sparks[id.x] = spark;
}
