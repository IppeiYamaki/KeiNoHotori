// GPU の粒の土台（GpuParticlePass）: 生きている粒を 1 フレーム進める（メインの視点で 1 フレームに 1 回）。残りの秒が尽きた粒は、枠を空きの列へ返す。
// 種類ごとの動き（GpuParticles.hlsli の種類）:
// - 滴: 重力と空気の抵抗で落ちる。場面の深度（メインの視点。読めないフレームは当てない）で面を通り抜けたら、当たった点を当たりの列に書き、その枠をしぶきに変える
//   （しぶきを別の枠に生まない。同じ計算の中で空きを取ると、返すのと混ざるため）。生まれてすぐ（GPU_PARTICLE_DRIP_ARM_SECONDS）は、落とした体に当たらないよう当てない。
// - しぶき: 動かず、残りの秒で散る形を描く側が作る。
// - 雨（天気の見た目の w2）: 速さのまま落ちる。深度で面を通り抜けたら、その枠をしぶきに変える（当たりの列には書かない。雨で濡らすのは天気の値の側）。
// - 雪（w2）: 横に揺れながら落ちる。深度で面に当たったら止まり（packed の印 GPU_PARTICLE_FLAG_SNOW_LANDED）、GPU_PARTICLE_SNOW_REST_SECONDS で消える。
// - 雨と雪は、カメラから横に GPU_PARTICLE_WEATHER_KILL_HALF より離れたら消す（カメラが動いて箱の外に出た粒。深度は画面の中しか当てられないため）。
// - 火の粉（w5）: 浮いて揺れながら、残りの秒で消える。深度に当てない。
// - 滝つぼのしぶき（9e2w の c⑤）: 重力と空気の抵抗で落ちる。命は生む側が「滝つぼの水面の高さに戻る秒」にするので、深度に当てない（水面は深度を書かない）。
// - 滝つぼの霧（9e2w の c⑤）: 空気の抵抗で遅くなり、少し浮いて揺れながら、残りの秒で消える。深度に当てない。
#include "ComputeCommon.hlsli"
#include "GpuParticles.hlsli"

#pragma pack_matrix(row_major)

static const uint GPU_PARTICLE_SLOT_PARTICLES = 0; // 粒の列（UAV）
static const uint GPU_PARTICLE_SLOT_FREE_LIST = 1; // 空きの列（UAV）
static const uint GPU_PARTICLE_SLOT_HITS = 2;      // 当たりの列（UAV。頭に空きの数も持つ）
static const uint GPU_PARTICLE_SLOT_DEPTH = 3;     // 場面の深度（1 サンプルの SRV。g_gpHasDepth が 0 なら読まない）

static const uint GPU_PARTICLE_GROUP_SIZE = 64;              // 1 群の数（C++ の kGpuParticleGroupSize と同じ）
static const float GPU_PARTICLE_GRAVITY = 9.8f;              // 重力（m/秒²）
static const float GPU_PARTICLE_DRIP_DRAG = 0.3f;            // 滴の空気の抵抗（1 秒に速さが exp(−値) 倍）
static const float GPU_PARTICLE_DRIP_ARM_SECONDS = 0.08f;    // 生まれてから面に当て始めるまでの秒
static const float GPU_PARTICLE_DRIP_THICKNESS = 0.3f;       // 面の厚み（m。カメラからの距離で、面より奥にこれ以上いる粒は、手前の物に隠れているだけとみなし当てない）
static const float GPU_PARTICLE_DRIP_HIT_AMOUNT = 0.03f;     // 滴 1 つが当たった所を濡らす量（当たりの列の w。WetnessSystem::AddWetnessAt の量）
static const float GPU_PARTICLE_SPLASH_SECONDS = 0.35f;      // しぶきの残る秒
static const float GPU_PARTICLE_SPLASH_LIFT = 0.003f;        // しぶきを面から浮かせる高さ（m）
static const float GPU_PARTICLE_FLOOR_Y = -1000.0f;          // これより下へ落ちた粒は消す
static const float GPU_PARTICLE_RAIN_SPLASH_SECONDS = 0.25f; // 雨が当たった所のしぶきの残る秒
static const float GPU_PARTICLE_SNOW_REST_SECONDS = 1.5f;    // 雪が面に止まってから消えるまでの秒
static const float GPU_PARTICLE_SNOW_SWAY = 0.35f;           // 雪の横の揺れの速さ（m/秒）
static const float GPU_PARTICLE_EMBER_LIFT = 1.6f;           // 火の粉の浮く力（m/秒²。生まれたて。冷えるにつれて 0 へ弱まる）
static const float GPU_PARTICLE_EMBER_GRAVITY = 0.7f;        // 火の粉を落とす重さ（m/秒²。浮く力が弱まった後半に勝ち、少し落ちる粒もある）
static const float GPU_PARTICLE_EMBER_DRAG = 2.2f;           // 火の粉の空気の抵抗（1 秒に速さが exp(−値) 倍。跳ね上がりをすぐ減速する）
static const float GPU_PARTICLE_EMBER_SWAY = 1.1f;           // 火の粉の乱れた揺れの速さ（m/秒）
static const float GPU_PARTICLE_SPRAY_DRAG = 0.6f;           // 滝つぼのしぶきの空気の抵抗（1 秒に速さが exp(−値) 倍）
static const float GPU_PARTICLE_MIST_DRAG = 0.8f;            // 滝つぼの霧の空気の抵抗
static const float GPU_PARTICLE_MIST_LIFT = 0.25f;           // 滝つぼの霧の浮く力（m/秒²）
static const float GPU_PARTICLE_CLOUD_GRAVITY = 3.0f;        // 密なしぶきの重さ（m/秒²。霧のように漂いながら落ちる）
static const float GPU_PARTICLE_CLOUD_DRAG = 3.0f;           // 密なしぶきの空気の抵抗
static const float GPU_PARTICLE_FOAM_DRAG = 1.5f;            // 泡の輪の流れの止まり方
static const float GPU_PARTICLE_MIST_SWAY = 0.3f;            // 滝つぼの霧の横の揺れの速さ（m/秒）

cbuffer GpuParticleUpdateBuffer : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    float4x4 g_gpViewProjection;        // メインの視点のビュー × 射影（行ベクトルの形）
    float4x4 g_gpInverseViewProjection; // その逆
    float3 g_gpCameraPosition;          // カメラの位置（ワールド）
    float g_gpDeltaTime;                // 進める秒
    uint2 g_gpDepthSize;                // 深度の大きさ（画素）
    uint g_gpHasDepth;                  // 1 なら深度で当てる
    uint g_gpPad;
};

// 粒の位置が、場面の深度の面を thickness の厚みの中で通り抜けたか。通り抜けていれば、面の点（ワールド）を返す
bool TryHitSceneDepth(float3 position, float thickness, out float3 surface)
{
    surface = position;
    if (g_gpHasDepth == 0u)
    {
        return false;
    }
    const float4 clip = mul(float4(position, 1.0f), g_gpViewProjection);
    const float3 ndc = clip.xyz / max(clip.w, 1.0e-6f);
    if (!(clip.w > 0.0f && all(abs(ndc.xy) < 1.0f)))
    {
        return false;
    }
    const uint2 pixel = min(uint2(float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f) * float2(g_gpDepthSize)), g_gpDepthSize - 1u);
    Texture2D<float> sceneDepth = ResourceDescriptorHeap[GetComputeIndex(GPU_PARTICLE_SLOT_DEPTH)];
    const float depth = sceneDepth.Load(int3(pixel, 0));
    if (!(depth < 1.0f))
    {
        return false;
    }
    const float2 uv = (float2(pixel) + 0.5f) / float2(g_gpDepthSize);
    const float4 world = mul(float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f), g_gpInverseViewProjection);
    surface = world.xyz / world.w;
    const float particleDistance = distance(g_gpCameraPosition, position);
    const float surfaceDistance = distance(g_gpCameraPosition, surface);
    return particleDistance >= surfaceDistance && particleDistance - surfaceDistance < thickness;
}

[numthreads(GPU_PARTICLE_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint index = id.x;
    if (index >= GPU_PARTICLE_CAPACITY)
    {
        return;
    }
    RWByteAddressBuffer particles = ResourceDescriptorHeap[GetComputeIndex(GPU_PARTICLE_SLOT_PARTICLES)];
    GpuParticle particle = LoadGpuParticle(particles, index);
    if (!(particle.life > 0.0f))
    {
        return;
    }
    RWByteAddressBuffer freeList = ResourceDescriptorHeap[GetComputeIndex(GPU_PARTICLE_SLOT_FREE_LIST)];
    RWByteAddressBuffer hits = ResourceDescriptorHeap[GetComputeIndex(GPU_PARTICLE_SLOT_HITS)];
    particle.life -= g_gpDeltaTime;
    if (particle.life <= 0.0f || particle.position.y < GPU_PARTICLE_FLOOR_Y)
    {
        particle.life = 0.0f;
        StoreGpuParticle(particles, index, particle);
        FreeGpuParticle(freeList, hits, index);
        return;
    }
    const uint kind = GetGpuParticleKind(particle.packed);
    if ((kind == GPU_PARTICLE_KIND_RAIN || kind == GPU_PARTICLE_KIND_SNOW) && any(abs(particle.position.xz - g_gpCameraPosition.xz) > GPU_PARTICLE_WEATHER_KILL_HALF))
    {
        particle.life = 0.0f;
        StoreGpuParticle(particles, index, particle);
        FreeGpuParticle(freeList, hits, index);
        return;
    }
    if (kind == GPU_PARTICLE_KIND_RAIN)
    {
        particle.position += particle.velocity * g_gpDeltaTime;
        // 面の厚みは、1 フレームに進む長さより厚くする（30 fps でも面を飛び越さない。H の答えの 5）
        const float thickness = max(GPU_PARTICLE_DRIP_THICKNESS, length(particle.velocity) * g_gpDeltaTime * 1.5f);
        float3 surface;
        if (TryHitSceneDepth(particle.position, thickness, surface))
        {
            particle.position = surface + float3(0.0f, GPU_PARTICLE_SPLASH_LIFT, 0.0f);
            particle.velocity = float3(0.0f, 0.0f, 0.0f);
            particle.life = GPU_PARTICLE_RAIN_SPLASH_SECONDS;
            particle.packed = PackGpuParticleKind(GPU_PARTICLE_KIND_WATER_SPLASH, GPU_PARTICLE_RAIN_SPLASH_SECONDS);
        }
    }
    else if (kind == GPU_PARTICLE_KIND_SNOW)
    {
        if ((GetGpuParticleFlags(particle.packed) & GPU_PARTICLE_FLAG_SNOW_LANDED) == 0u)
        {
            // 横の揺れ（残りの秒と枠の番号で決まる、ゆっくりした向きの変わり）
            const float phase = particle.life * 1.7f + (float)index * 0.37f;
            const float3 sway = float3(sin(phase), 0.0f, cos(phase * 0.8f)) * GPU_PARTICLE_SNOW_SWAY;
            particle.position += (particle.velocity + sway) * g_gpDeltaTime;
            const float thickness = max(GPU_PARTICLE_DRIP_THICKNESS, length(particle.velocity) * g_gpDeltaTime * 1.5f);
            float3 surface;
            if (TryHitSceneDepth(particle.position, thickness, surface))
            {
                particle.position = surface + float3(0.0f, GPU_PARTICLE_SPLASH_LIFT, 0.0f);
                particle.velocity = float3(0.0f, 0.0f, 0.0f);
                particle.life = min(particle.life, GPU_PARTICLE_SNOW_REST_SECONDS);
                particle.packed = SetGpuParticleFlags(particle.packed, GPU_PARTICLE_FLAG_SNOW_LANDED);
            }
        }
    }
    else if (kind == GPU_PARTICLE_KIND_EMBER)
    {
        // 残りの命の割合（1 で生まれたて）。浮く力は冷えるにつれて弱まり、後半は重さが勝つ
        const float remaining = saturate(particle.life / max(GetGpuParticleStartLife(particle.packed), 1.0e-3f));
        particle.velocity.y += (GPU_PARTICLE_EMBER_LIFT * remaining - GPU_PARTICLE_EMBER_GRAVITY * (1.0f - remaining)) * g_gpDeltaTime;
        particle.velocity *= exp(-GPU_PARTICLE_EMBER_DRAG * g_gpDeltaTime);
        // 乱れた揺れ: 粒ごとに速さの違う 2 つの揺れを重ね、向きがゆっくり変わる（横へ流れる）
        const float rate = 1.5f + frac((float)index * 0.7548777f) * 3.0f;
        const float phase = particle.life * rate + (float)index * 0.53f;
        const float3 sway = float3(sin(phase) + 0.5f * sin(phase * 2.3f + 1.7f), 0.3f * sin(phase * 1.9f), cos(phase * 1.3f) + 0.5f * cos(phase * 2.9f + 0.4f));
        particle.position += (particle.velocity + sway * GPU_PARTICLE_EMBER_SWAY) * g_gpDeltaTime;
    }
    else if (kind == GPU_PARTICLE_KIND_WATERFALL_SPRAY)
    {
        particle.velocity.y -= GPU_PARTICLE_GRAVITY * g_gpDeltaTime;
        particle.velocity *= exp(-GPU_PARTICLE_SPRAY_DRAG * g_gpDeltaTime);
        particle.position += particle.velocity * g_gpDeltaTime;
    }
    else if (kind == GPU_PARTICLE_KIND_SPRAY_CLOUD)
    {
        particle.velocity.y -= GPU_PARTICLE_CLOUD_GRAVITY * g_gpDeltaTime;
        particle.velocity *= exp(-GPU_PARTICLE_CLOUD_DRAG * g_gpDeltaTime);
        particle.position += particle.velocity * g_gpDeltaTime;
    }
    else if (kind == GPU_PARTICLE_KIND_FOAM_RING)
    {
        particle.velocity *= exp(-GPU_PARTICLE_FOAM_DRAG * g_gpDeltaTime);
        particle.position += float3(particle.velocity.x, 0.0f, particle.velocity.z) * g_gpDeltaTime;
    }
    else if (kind == GPU_PARTICLE_KIND_WATERFALL_MIST)
    {
        const float phase = particle.life * 0.9f + (float)index * 0.41f;
        particle.velocity *= exp(-GPU_PARTICLE_MIST_DRAG * g_gpDeltaTime);
        particle.velocity.y += GPU_PARTICLE_MIST_LIFT * g_gpDeltaTime;
        particle.position += (particle.velocity + float3(sin(phase), 0.0f, cos(phase * 1.2f)) * GPU_PARTICLE_MIST_SWAY) * g_gpDeltaTime;
    }
    else if (kind == GPU_PARTICLE_KIND_WATER_DRIP)
    {
        particle.velocity.y -= GPU_PARTICLE_GRAVITY * g_gpDeltaTime;
        particle.velocity *= exp(-GPU_PARTICLE_DRIP_DRAG * g_gpDeltaTime);
        particle.position += particle.velocity * g_gpDeltaTime;
        const float age = GetGpuParticleStartLife(particle.packed) - particle.life;
        if (g_gpHasDepth != 0u && age > GPU_PARTICLE_DRIP_ARM_SECONDS)
        {
            const float4 clip = mul(float4(particle.position, 1.0f), g_gpViewProjection);
            const float3 ndc = clip.xyz / max(clip.w, 1.0e-6f);
            if (clip.w > 0.0f && all(abs(ndc.xy) < 1.0f))
            {
                const uint2 pixel = min(uint2(float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f) * float2(g_gpDepthSize)), g_gpDepthSize - 1u);
                Texture2D<float> sceneDepth = ResourceDescriptorHeap[GetComputeIndex(GPU_PARTICLE_SLOT_DEPTH)];
                const float depth = sceneDepth.Load(int3(pixel, 0));
                if (depth < 1.0f)
                {
                    const float2 uv = (float2(pixel) + 0.5f) / float2(g_gpDepthSize);
                    const float4 world = mul(float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f), g_gpInverseViewProjection);
                    const float3 surface = world.xyz / world.w;
                    const float particleDistance = distance(g_gpCameraPosition, particle.position);
                    const float surfaceDistance = distance(g_gpCameraPosition, surface);
                    if (particleDistance >= surfaceDistance && particleDistance - surfaceDistance < GPU_PARTICLE_DRIP_THICKNESS)
                    {
                        RecordGpuParticleHit(hits, surface, GPU_PARTICLE_DRIP_HIT_AMOUNT);
                        particle.position = surface + float3(0.0f, GPU_PARTICLE_SPLASH_LIFT, 0.0f);
                        particle.velocity = float3(0.0f, 0.0f, 0.0f);
                        particle.life = GPU_PARTICLE_SPLASH_SECONDS;
                        particle.packed = PackGpuParticleKind(GPU_PARTICLE_KIND_WATER_SPLASH, GPU_PARTICLE_SPLASH_SECONDS);
                    }
                }
            }
        }
    }
    StoreGpuParticle(particles, index, particle);
}
