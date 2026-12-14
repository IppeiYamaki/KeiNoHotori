// GPU の粒の土台（GpuParticlePass。濡れの仕組みの wt4 で作り、R の雨と雪が後で種類を足して乗る。計画の問 H7・W4-1 の A）が共有する物。
// 資源（どれも生のバッファ。C++ の GpuParticlePass が作る）:
// - 粒の列: 32 バイト × GPU_PARTICLE_CAPACITY（struct GpuParticle。残りの秒が 0 以下の枠は空き）
// - 空きの列: uint × GPU_PARTICLE_CAPACITY（空いた枠の番号を積む）
// - 当たりの列: 頭の 16 バイト（当たりの数、生めなかった数、空きの列に積んである番号の数）と、float4 × GPU_PARTICLE_MAX_HITS（当たった点 xyz と量 w）。C++ が数フレームごとに読み戻して、頭の当たりの数と生めなかった数を 0 に戻す
// 生む（GpuParticleEmit）のは、ほかのパスの計算（濡れの仕組みの流れの計算など）。空きを返す（GpuParticleFree）のは、進める計算（GpuParticleUpdateCS）だけ。
// 生むのと返すのを同じ計算の中で混ぜない（積むのと取るのが同時に起きると、取った番号がまだ書かれていないことがある）。
#ifndef ENGINE_GPU_PARTICLES_HLSLI
#define ENGINE_GPU_PARTICLES_HLSLI

static const uint GPU_PARTICLE_CAPACITY = 16384; // 粒の枠の数（C++ の kGpuParticleCapacity と同じ。天気の見た目の w2 で 8,192 から上げた）
static const uint GPU_PARTICLE_STRIDE = 32;      // 粒 1 つのバイト数（C++ の kGpuParticleStride と同じ）
static const uint GPU_PARTICLE_MAX_HITS = 64;    // 当たりの数の上限（C++ の kGpuParticleMaxHits と同じ）
static const uint GPU_PARTICLE_HITS_COUNT = 0;   // 当たりの列の頭: 当たりの数
static const uint GPU_PARTICLE_HITS_FAILURES = 4; // 当たりの列の頭: 空きが無くて生めなかった数
static const uint GPU_PARTICLE_HITS_FREE_COUNT = 8; // 当たりの列の頭: 空きの列に積んである番号の数（読み戻しの後も 0 に戻さない）
static const uint GPU_PARTICLE_HITS_FIRST = 16;  // 当たりの列の 1 つ目の位置

// 種類（C++ の GpuParticleKind と同じ値）
static const uint GPU_PARTICLE_KIND_WATER_DRIP = 0;   // 濡れの仕組みの滴
static const uint GPU_PARTICLE_KIND_WATER_SPLASH = 1; // 滴か雨が当たった所のしぶき
static const uint GPU_PARTICLE_KIND_RAIN = 2;         // 雨（天気の見た目の w2）
static const uint GPU_PARTICLE_KIND_SNOW = 3;         // 雪（w2）
static const uint GPU_PARTICLE_KIND_EMBER = 4;        // 火の粉（w5）
static const uint GPU_PARTICLE_KIND_WATERFALL_SPRAY = 5; // 滝つぼのしぶき（9e2w の c⑤）
static const uint GPU_PARTICLE_KIND_WATERFALL_MIST = 6;  // 滝つぼと川の霧（9e2w の c⑤。R の水しぶきで、柔らかい縁と前方散乱を足した）
static const uint GPU_PARTICLE_KIND_SPRAY_CLOUD = 7;     // 密なしぶき（R の水しぶき。柔らかい板を、細胞の模様で削って消す）
static const uint GPU_PARTICLE_KIND_FOAM_RING = 8;       // 泡の輪（R の水しぶき。水平に寝かせた板が広がって薄れる）

// 柔らかい縁の種類（GpuParticlePass の 2 回目の描画だけで描く。場面の深度との距離の差で縁を消す）
bool IsGpuParticleSoftKind(uint kind)
{
    return kind == GPU_PARTICLE_KIND_WATERFALL_MIST || kind == GPU_PARTICLE_KIND_SPRAY_CLOUD || kind == GPU_PARTICLE_KIND_FOAM_RING;
}

// packed のビット: 0〜7 が種類、8〜15 が種類ごとの印（雪は 1 で「面に止まっている」）、16〜31 が生まれた時の命（half）
static const uint GPU_PARTICLE_FLAG_SHIFT = 8;
static const uint GPU_PARTICLE_FLAG_SNOW_LANDED = 1;
// 密なしぶきは、印に板の大きさの倍率を 1/64 刻みで持つ（0 は印の無い粒で、1 倍として読む。C++ の kMin/MaxWaterSprayCloudSizeScale で収めた値を入れる）
static const float GPU_PARTICLE_CLOUD_SIZE_STEPS = 64.0f;

// 天気の粒（雨と雪）を置くカメラの周りの箱（C++ の WeatherParticlePass と同じ値）。進め方は、横にこれより外へ出た雨と雪を消す
static const float GPU_PARTICLE_WEATHER_BOX_HALF = 20.0f;   // 箱の横の半分の幅（m）
static const float GPU_PARTICLE_WEATHER_KILL_HALF = 24.0f;  // これより横に離れた雨と雪を消す（m）

// 粒 1 つ（32 バイト）
struct GpuParticle
{
    float3 position; // ワールドの位置（m）
    float life;      // 残りの秒（0 以下は空きの枠）
    float3 velocity; // 速さ（m/秒）
    uint packed;     // 下の 8 ビットが種類、上の 16 ビットが生まれた時の残りの秒（half）
};

GpuParticle LoadGpuParticle(RWByteAddressBuffer particles, uint index)
{
    GpuParticle particle;
    const uint address = index * GPU_PARTICLE_STRIDE;
    const float4 first = asfloat(particles.Load4(address));
    const uint4 second = particles.Load4(address + 16u);
    particle.position = first.xyz;
    particle.life = first.w;
    particle.velocity = asfloat(second.xyz);
    particle.packed = second.w;
    return particle;
}

void StoreGpuParticle(RWByteAddressBuffer particles, uint index, GpuParticle particle)
{
    const uint address = index * GPU_PARTICLE_STRIDE;
    particles.Store4(address, asuint(float4(particle.position, particle.life)));
    particles.Store4(address + 16u, uint4(asuint(particle.velocity), particle.packed));
}

uint PackGpuParticleKind(uint kind, float startLife)
{
    return (kind & 0xFFu) | (f32tof16(startLife) << 16);
}

uint GetGpuParticleKind(uint packed)
{
    return packed & 0xFFu;
}

uint GetGpuParticleFlags(uint packed)
{
    return (packed >> GPU_PARTICLE_FLAG_SHIFT) & 0xFFu;
}

uint SetGpuParticleFlags(uint packed, uint flags)
{
    return (packed & ~(0xFFu << GPU_PARTICLE_FLAG_SHIFT)) | ((flags & 0xFFu) << GPU_PARTICLE_FLAG_SHIFT);
}

float GetGpuParticleStartLife(uint packed)
{
    return f16tof32(packed >> 16);
}

// 密なしぶきの板の大きさの倍率を印の値にする（1/64 刻み。1〜255 に収める）
uint EncodeGpuParticleCloudSizeScale(float scale)
{
    return (uint)clamp(round(scale * GPU_PARTICLE_CLOUD_SIZE_STEPS), 1.0f, 255.0f);
}

// 印の値から密なしぶきの板の大きさの倍率を戻す（0 は印の無い粒で 1 倍）
float DecodeGpuParticleCloudSizeScale(uint flags)
{
    return flags == 0u ? 1.0f : (float)flags / GPU_PARTICLE_CLOUD_SIZE_STEPS;
}

// 粒を 1 つ生む（空きの列から番号を取って書く。flags は種類ごとの印）。空きが無ければ生まず、当たりの列の頭の「生めなかった数」に 1 を足して false
bool EmitGpuParticleWithFlags(RWByteAddressBuffer particles, RWByteAddressBuffer freeList, RWByteAddressBuffer hits, float3 position,
                              float3 velocity, float life, uint kind, uint flags)
{
    uint previous = 0;
    hits.InterlockedAdd(GPU_PARTICLE_HITS_FREE_COUNT, 0xFFFFFFFFu, previous); // 1 を引く
    if ((int)previous <= 0)
    {
        hits.InterlockedAdd(GPU_PARTICLE_HITS_FREE_COUNT, 1u); // 引きすぎた分を戻す
        hits.InterlockedAdd(GPU_PARTICLE_HITS_FAILURES, 1u);
        return false;
    }
    const uint index = freeList.Load((previous - 1u) * 4u);
    GpuParticle particle;
    particle.position = position;
    particle.life = life;
    particle.velocity = velocity;
    particle.packed = SetGpuParticleFlags(PackGpuParticleKind(kind, life), flags);
    StoreGpuParticle(particles, index, particle);
    return true;
}

// 粒を 1 つ生む（印なし）
bool EmitGpuParticle(RWByteAddressBuffer particles, RWByteAddressBuffer freeList, RWByteAddressBuffer hits, float3 position,
                     float3 velocity, float life, uint kind)
{
    return EmitGpuParticleWithFlags(particles, freeList, hits, position, velocity, life, kind, 0u);
}

// 粒の枠を空きの列へ返す（GpuParticleUpdateCS だけが呼ぶ）
void FreeGpuParticle(RWByteAddressBuffer freeList, RWByteAddressBuffer hits, uint index)
{
    uint slot = 0;
    hits.InterlockedAdd(GPU_PARTICLE_HITS_FREE_COUNT, 1u, slot);
    freeList.Store(slot * 4u, index);
}

// 当たりを 1 つ書く（上限を超えた分は捨てる）
void RecordGpuParticleHit(RWByteAddressBuffer hits, float3 position, float amount)
{
    uint slot = 0;
    hits.InterlockedAdd(GPU_PARTICLE_HITS_COUNT, 1u, slot);
    if (slot < GPU_PARTICLE_MAX_HITS)
    {
        hits.Store4(GPU_PARTICLE_HITS_FIRST + slot * 16u, asuint(float4(position, amount)));
    }
}

#endif // ENGINE_GPU_PARTICLES_HLSLI
