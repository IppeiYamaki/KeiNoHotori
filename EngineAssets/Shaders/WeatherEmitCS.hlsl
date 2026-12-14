// 天気の粒（雨と雪）と火の粉と水しぶきを GPU の粒の土台に生む（WeatherParticlePass。天気の見た目の w2・w5）。1 つの線が 1 つの候補（前の g_weRainCount 個が雨、次の
// g_weSnowCount 個が雪、後の g_weEmberCount 個が火の粉。火の粉は、出どころを乱数で 1 つ選び、その重心の周りに生む）。
// 候補の点は、カメラの周りの箱の中に一様に置き、その点の強さ（降る場所の円と縁。その降り物の場所が無ければ 1）の割合だけ生む。
// 降る場所に高さの上限があれば、高さごとに、それより上に上限がある場所のうち一番強い物で決める。上限より上の候補は、上限まで下ろして生む。
// 生む前に空きの数を読み、g_weMinFree を切っていれば生まない（土台の「生めなかった数」を増やさない。滴の枠を残す）。当たりの列には書かない。
#include "ComputeCommon.hlsli"
#include "GpuParticles.hlsli"

static const uint WEATHER_SLOT_PARTICLES = 0; // 粒の列（UAV）
static const uint WEATHER_SLOT_FREE_LIST = 1; // 空きの列（UAV）
static const uint WEATHER_SLOT_HITS = 2;      // 当たりの列（UAV。頭の空きの数を読む）

static const uint WEATHER_GROUP_SIZE = 64;     // 1 群の数（C++ の kGroupSize と同じ）
static const uint WEATHER_MAX_AREAS = 16;      // 降る場所の数の上限（C++ の WeatherParticlePass::kMaxAreas と同じ）
static const uint WEATHER_MAX_SPRAY_SOURCES = 64; // 水しぶきの出どころの数の上限（C++ の WeatherParticlePass::kMaxSpraySources と同じ）
static const uint WEATHER_MAX_EMBER_SOURCES = 32; // 火の粉の出どころの数の上限（C++ の WeatherParticlePass::kMaxEmberSources と同じ）
static const float WEATHER_RAIN_BELOW = 10.0f; // 雨の箱の底（カメラから下へ。高さ 30 m。C++ の kRainBoxHeight と合わせる）
static const float WEATHER_RAIN_HEIGHT = 30.0f;
static const float WEATHER_SNOW_BELOW = 4.0f;  // 雪の箱の底（カメラから下へ。高さ 10 m。C++ の kSnowBoxHeight と合わせる）
static const float WEATHER_SNOW_HEIGHT = 10.0f;
static const float WEATHER_RAIN_SPEED = 9.0f;  // 雨の落ちる速さ（m/秒。乱数で +0〜2）
static const float WEATHER_SNOW_SPEED = 0.9f;  // 雪の落ちる速さ（m/秒。乱数で +0〜0.6）
static const float WEATHER_MAX_LIFE = 8.5f;    // 命の上限（秒。土台の kIdleFrames の 10 秒より短い）

cbuffer WeatherEmitBuffer : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    float3 g_weCameraPosition; // カメラの位置（ワールド）
    float g_weDeltaTime;       // このフレームの秒
    float3 g_weWind;           // 風（m/秒）
    uint g_weSeed;             // 乱数の種（フレームごとに変わる）
    uint g_weRainCount;        // 雨の候補の数
    uint g_weSnowCount;        // 雪の候補の数
    uint g_weAreaCount;        // 降る場所の数
    uint g_weMinFree;          // 生むのに要る空きの数
    uint g_weHasRainAreas;     // 雨の場所が 1 つでもあるか
    uint g_weHasSnowAreas;     // 雪の場所が 1 つでもあるか
    uint g_weEmberCount;       // 火の粉の候補の数
    uint g_weEmberSourceCount; // 火の粉の出どころの数
    float4 g_weAreas[WEATHER_MAX_AREAS];      // 中心の x、中心の z、半径、縁の幅
    float4 g_weAreaValues[WEATHER_MAX_AREAS]; // 強さ、雪なら 1、降り始める高さの上限（ワールドの y）
    float4 g_weEmberSources[WEATHER_MAX_EMBER_SOURCES]; // 火の粉の出どころ（重心の xyz、散らす半径）
    uint g_weSprayCount;       // 水しぶきの候補の数（R の水しぶき）
    uint g_weSpraySourceCount; // 水しぶきの出どころの数
    float g_weSprayTotalRate;  // 出どころの毎秒の数の和
    uint g_weSprayPad;
    float4 g_weSprayPositions[WEATHER_MAX_SPRAY_SOURCES];  // 出す所の xyz、広がりの cos
    float4 g_weSprayVelocities[WEATHER_MAX_SPRAY_SOURCES]; // 飛ばす向きと速さの xyz、その出どころの毎秒の数の和
    float4 g_weSprayRates[WEATHER_MAX_SPRAY_SOURCES];      // 層ごとの毎秒の数（しずく、密なしぶき、泡の輪、霧）
    float4 g_weSprayLines[WEATHER_MAX_SPRAY_SOURCES];      // 線の半分の xyz、線か奥行きがあれば 1（r1）
    float4 g_weSprayDepths[WEATHER_MAX_SPRAY_SOURCES];     // 奥行きの半分の xyz（r1）、w は密なしぶきの大きさの倍率
};

// 32 ビットの乱数（PCG の 1 段）
uint HashWeather(uint value)
{
    const uint state = value * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// 0〜1 の乱数（種を進める）
float NextWeatherRandom(inout uint seed)
{
    seed = HashWeather(seed);
    return (float)(seed >> 8) * (1.0f / 16777216.0f);
}

// 向き axis の周りの、cos の値が spreadCos 以上の円錐の中の向き（一様）
float3 SampleWeatherCone(float3 axis, float spreadCos, inout uint seed)
{
    const float cosTheta = lerp(spreadCos, 1.0f, NextWeatherRandom(seed));
    const float sinTheta = sqrt(saturate(1.0f - cosTheta * cosTheta));
    const float phi = NextWeatherRandom(seed) * 6.2831853f;
    const float3 helper = abs(axis.y) < 0.99f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    const float3 tangent = normalize(cross(helper, axis));
    const float3 bitangent = cross(axis, tangent);
    return normalize(axis * cosTheta + (tangent * cos(phi) + bitangent * sin(phi)) * sinTheta);
}

// 上限なし（C++ の WeatherArea::kNoCeiling）と、どの場所でも降らない印
static const float WEATHER_NO_CEILING = 3.402823466e+38f;
static const float WEATHER_NO_FALL = -3.402823466e+38f;

// その点で、強さが threshold（0〜1 の乱数）より大きい場所の、高さの上限の最大（場所が無い降り物は WEATHER_NO_CEILING、どの場所も threshold 以下なら WEATHER_NO_FALL）。
// 候補ごとに一様な threshold を 1 つ使うと、高さ y に残る割合は「上限が y より上の場所の、一番大きい強さ」になる（上限なしなら、一番大きい強さの割合だけ生むのと同じ）
float FindWeatherCeiling(float2 groundPoint, bool isSnow, float threshold)
{
    if ((isSnow ? g_weHasSnowAreas : g_weHasRainAreas) == 0u)
    {
        return WEATHER_NO_CEILING;
    }
    float ceilingHeight = WEATHER_NO_FALL;
    for (uint i = 0; i < g_weAreaCount; ++i)
    {
        if ((g_weAreaValues[i].y > 0.5f) != isSnow)
        {
            continue;
        }
        const float4 area = g_weAreas[i];
        const float distanceToCenter = length(groundPoint - area.xy);
        if (distanceToCenter >= area.z)
        {
            continue;
        }
        const float edge = min(area.w, area.z);
        const float inside = edge > 0.0f ? saturate((area.z - distanceToCenter) / edge) : 1.0f;
        if (g_weAreaValues[i].x * inside > threshold)
        {
            ceilingHeight = max(ceilingHeight, g_weAreaValues[i].z);
        }
    }
    return ceilingHeight;
}

[numthreads(WEATHER_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint index = id.x;
    if (index >= g_weRainCount + g_weSnowCount + g_weEmberCount + g_weSprayCount)
    {
        return;
    }
    RWByteAddressBuffer hits = ResourceDescriptorHeap[GetComputeIndex(WEATHER_SLOT_HITS)];
    // 空きが少なければ生まない（読んでから取るまでに数が動いても、余白が吸う）
    if ((int)hits.Load(GPU_PARTICLE_HITS_FREE_COUNT) < (int)g_weMinFree)
    {
        return;
    }
    uint seed = HashWeather(index * 9781u + g_weSeed * 6271u);
    RWByteAddressBuffer particles = ResourceDescriptorHeap[GetComputeIndex(WEATHER_SLOT_PARTICLES)];
    RWByteAddressBuffer freeList = ResourceDescriptorHeap[GetComputeIndex(WEATHER_SLOT_FREE_LIST)];
    if (index >= g_weRainCount + g_weSnowCount + g_weEmberCount)
    {
        // 水しぶき（R の水しぶき）: 出どころを毎秒の数の比で選び、層をその出どころの比で選ぶ
        float pick = NextWeatherRandom(seed) * g_weSprayTotalRate;
        uint sourceIndex = 0;
        for (; sourceIndex + 1u < g_weSpraySourceCount; ++sourceIndex)
        {
            pick -= g_weSprayVelocities[sourceIndex].w;
            if (pick < 0.0f)
            {
                break;
            }
        }
        const float4 place = g_weSprayPositions[sourceIndex];
        const float4 launch = g_weSprayVelocities[sourceIndex];
        const float4 rates = g_weSprayRates[sourceIndex];
        // 線か奥行きのある出どころだけ、線の上と奥行きの中から一様に出す所を選ぶ（r1。点はこの乱数を使わない。使うと後の乱数がずれ、点の絵が変わるため）
        float3 center = place.xyz;
        const float4 halfLine = g_weSprayLines[sourceIndex];
        if (halfLine.w > 0.5f)
        {
            center += halfLine.xyz * (NextWeatherRandom(seed) * 2.0f - 1.0f);
            center += g_weSprayDepths[sourceIndex].xyz * (NextWeatherRandom(seed) * 2.0f - 1.0f);
        }
        float layerPick = NextWeatherRandom(seed) * max(launch.w, 1.0e-6f);
        const float speed = length(launch.xyz);
        const float3 axis = speed > 1.0e-4f ? launch.xyz / speed : float3(0.0f, 1.0f, 0.0f);
        const float3 direction = SampleWeatherCone(axis, place.w, seed);
        if (layerPick < rates.x)
        {
            // しずく: 伸ばした板が、強い重さで落ちる（命 0.25〜0.35 秒）
            const float3 position = center + (float3(NextWeatherRandom(seed), NextWeatherRandom(seed), NextWeatherRandom(seed)) - 0.5f) * 0.3f;
            EmitGpuParticle(particles, freeList, hits, position, direction * speed * (0.6f + 0.6f * NextWeatherRandom(seed)), 0.25f + 0.1f * NextWeatherRandom(seed),
                            GPU_PARTICLE_KIND_WATERFALL_SPRAY);
            return;
        }
        layerPick -= rates.x;
        if (layerPick < rates.y)
        {
            // 密なしぶき: 弱めに飛ばし、漂いながら削れて消える（命 0.6〜1.0 秒）
            const float3 position = center + (float3(NextWeatherRandom(seed), NextWeatherRandom(seed), NextWeatherRandom(seed)) - 0.5f) * 0.5f;
            EmitGpuParticleWithFlags(particles, freeList, hits, position, direction * speed * (0.2f + 0.25f * NextWeatherRandom(seed)), 0.6f + 0.4f * NextWeatherRandom(seed),
                                     GPU_PARTICLE_KIND_SPRAY_CLOUD, EncodeGpuParticleCloudSizeScale(g_weSprayDepths[sourceIndex].w));
            return;
        }
        layerPick -= rates.y;
        if (layerPick < rates.z)
        {
            // 泡の輪: 出す所の高さの水平な面に、少し散らして寝かせる（命 1〜2 秒。飛ばす向きの水平の分で少し流れる）
            const float angle = NextWeatherRandom(seed) * 6.2831853f;
            const float radius = sqrt(NextWeatherRandom(seed)) * 0.8f;
            const float3 position = center + float3(cos(angle) * radius, 0.02f, sin(angle) * radius);
            EmitGpuParticle(particles, freeList, hits, position, float3(launch.x, 0.0f, launch.z) * 0.15f, 1.0f + NextWeatherRandom(seed), GPU_PARTICLE_KIND_FOAM_RING);
            return;
        }
        // 霧: 大きく遅く、ゆっくり昇る（命 3.5〜4.5 秒）
        const float3 position = center + (float3(NextWeatherRandom(seed), NextWeatherRandom(seed) * 0.5f, NextWeatherRandom(seed)) - 0.5f) * 1.0f;
        EmitGpuParticle(particles, freeList, hits, position, direction * speed * 0.08f + float3(0.0f, 0.3f, 0.0f), 3.5f + NextWeatherRandom(seed),
                        GPU_PARTICLE_KIND_WATERFALL_MIST);
        return;
    }
    if (index >= g_weRainCount + g_weSnowCount)
    {
        // 火の粉: 出どころを 1 つ選び、重心の周りの円の中から、上へ舞わせる
        const uint sourceIndex = min((uint)(NextWeatherRandom(seed) * (float)g_weEmberSourceCount), g_weEmberSourceCount - 1u);
        const float4 source = g_weEmberSources[sourceIndex];
        const float angle = NextWeatherRandom(seed) * 6.2831853f;
        const float radius = sqrt(NextWeatherRandom(seed)) * source.w;
        const float3 position = source.xyz + float3(cos(angle) * radius, 0.1f, sin(angle) * radius);
        const float3 velocity = float3((NextWeatherRandom(seed) - 0.5f) * 1.6f, 2.0f + NextWeatherRandom(seed) * 2.0f, (NextWeatherRandom(seed) - 0.5f) * 1.6f) + g_weWind * 0.5f;
        const float life = 1.5f + NextWeatherRandom(seed);
        EmitGpuParticle(particles, freeList, hits, position, velocity, life, GPU_PARTICLE_KIND_EMBER);
        return;
    }
    const bool isSnow = index >= g_weRainCount;
    const float2 groundPoint = g_weCameraPosition.xz + (float2(NextWeatherRandom(seed), NextWeatherRandom(seed)) * 2.0f - 1.0f) * GPU_PARTICLE_WEATHER_BOX_HALF;
    const float ceilingHeight = FindWeatherCeiling(groundPoint, isSnow, NextWeatherRandom(seed));
    const float below = isSnow ? WEATHER_SNOW_BELOW : WEATHER_RAIN_BELOW;
    const float height = isSnow ? WEATHER_SNOW_HEIGHT : WEATHER_RAIN_HEIGHT;
    const float bottom = g_weCameraPosition.y - below;
    if (ceilingHeight <= bottom)
    {
        return; // どの場所でも降らないか、箱の全部が上限より上
    }
    // 高さは箱の底から数える（命は、ワールドの高さから底を引かずに出す。底を引くと丸めの差が入り、上限なしの粒が、上限を足す前と同じにならない）
    float fallHeight = NextWeatherRandom(seed) * height;
    float y = bottom + fallHeight;
    const float speed = isSnow ? WEATHER_SNOW_SPEED + NextWeatherRandom(seed) * 0.6f : WEATHER_RAIN_SPEED + NextWeatherRandom(seed) * 2.0f;
    if (y > ceilingHeight)
    {
        // 上限まで下ろす（上限より上から落ちて来る分の代わり。下ろさずに捨てると、上限の下が広く薄くなる）。1 フレームに落ちる分だけ下へ散らし、1 枚の面に並ばないようにする
        // （このフレームの GpuParticlePass も 1 フレーム進めるので、上限のすぐ下の 1〜2 フレームに落ちる分は薄い）
        fallHeight = ceilingHeight - bottom;
        fallHeight -= NextWeatherRandom(seed) * min(speed * g_weDeltaTime, fallHeight);
        y = bottom + fallHeight;
    }
    const float3 velocity = float3(0.0f, -speed, 0.0f) + g_weWind;
    // 命は、箱の底まで落ちる時間（箱の中の高さが一様なので、箱の中の粒の数が高さで偏らない）
    const float life = clamp(fallHeight / speed, 0.05f, WEATHER_MAX_LIFE);
    EmitGpuParticle(particles, freeList, hits, float3(groundPoint.x, y, groundPoint.y), velocity, life, isSnow ? GPU_PARTICLE_KIND_SNOW : GPU_PARTICLE_KIND_RAIN);
}
