// 雲の模様の絵（9e2w の b①）を作る計算シェーダー。AtmosphereTables が、雲の量が初めて 0 より大きくなったフレームに 1 回だけ流す。
// R は形（Perlin の fbm を Worley で削った「Perlin-Worley」）、G は細かい凹凸（細かい Worley の fbm）。どちらも絵の端でつながる（タイルする）。
// 考え方は Schneider 2015（"The Real-time Volumetric Cloudscapes of Horizon Zero Dawn" の Perlin-Worley）で、式は自作（FW12-LIB-002）。
// 定数は大気の表と同じ AtmosphereBuildBuffer（b13）の、書く先の番号と大きさだけを使う。

#include "AtmosphereBuild.hlsli"

// 格子と種から 32 ビットのハッシュを作る
uint HashCloudCell(int2 cell, uint seed)
{
    uint h = (uint)cell.x * 1597334677u ^ (uint)cell.y * 3812015801u ^ seed * 2654435761u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

// 格子の番号を周期で巻き戻す（負の番号も 0〜周期 − 1 にする）
int2 WrapCloudCell(int2 cell, int period)
{
    return ((cell % period) + period) % period;
}

// 周期 period（格子の数）でつながる Perlin のノイズ（およそ −0.7〜0.7）。p は格子の単位の位置
float EvaluatePeriodicPerlin(float2 p, int period, uint seed)
{
    const int2 base = (int2)floor(p);
    const float2 f = p - (float2)base;
    const float2 w = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    float corners[4];
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const int2 offset = int2(i & 1, i >> 1);
        const float angle = (float)(HashCloudCell(WrapCloudCell(base + offset, period), seed) & 0xffffu) * (6.2831853f / 65536.0f);
        corners[i] = dot(float2(cos(angle), sin(angle)), f - (float2)offset);
    }
    return lerp(lerp(corners[0], corners[1], w.x), lerp(corners[2], corners[3], w.x), w.y);
}

// 周期 period でつながる Worley のノイズ（いちばん近い点までの距離。0〜およそ 1）
float EvaluatePeriodicWorley(float2 p, int period, uint seed)
{
    const int2 base = (int2)floor(p);
    float nearest = 1.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const int2 cell = base + int2(x, y);
            const uint h = HashCloudCell(WrapCloudCell(cell, period), seed);
            const float2 feature = (float2)cell + float2((float)(h & 0xffffu), (float)(h >> 16)) / 65535.0f;
            nearest = min(nearest, length(feature - p));
        }
    }
    return saturate(nearest);
}

// 3 段の Worley の fbm を、明るい所が点の近くになる向き（1 − 距離）で返す
float EvaluateWorleyFbm(float2 uv, int frequency, uint seed)
{
    const float d = 0.625f * EvaluatePeriodicWorley(uv * frequency, frequency, seed) + 0.25f * EvaluatePeriodicWorley(uv * frequency * 2, frequency * 2, seed + 1u) +
                    0.125f * EvaluatePeriodicWorley(uv * frequency * 4, frequency * 4, seed + 2u);
    return 1.0f - d;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_atmosphereOutputWidth || id.y >= g_atmosphereOutputHeight)
    {
        return;
    }
    const float2 uv = ((float2)id.xy + 0.5f) / float2((float)g_atmosphereOutputWidth, (float)g_atmosphereOutputHeight);
    // Perlin の fbm（4 段）を 0〜1 に寄せる
    float perlin = 0.0f;
    float amplitude = 0.5f;
    int frequency = 4;
    [unroll]
    for (uint octave = 0; octave < 4; ++octave)
    {
        perlin += amplitude * EvaluatePeriodicPerlin(uv * frequency, frequency, 11u + octave);
        amplitude *= 0.5f;
        frequency *= 2;
    }
    const float perlin01 = saturate(perlin * 0.75f + 0.5f);
    // 形: Perlin を、大きい Worley で削る（remap(perlin, worley − 1, 1, 0, 1)）。雲の塊が丸く、間がはっきりする
    const float worleyLow = EvaluateWorleyFbm(uv, 4, 31u);
    const float shape = saturate((perlin01 - (worleyLow - 1.0f)) / (2.0f - worleyLow));
    // 細かい凹凸: 細かい Worley の fbm
    const float detail = EvaluateWorleyFbm(uv, 16, 47u);
    RWTexture2D<float2> output = ResourceDescriptorHeap[g_atmosphereOutputIndex];
    output[id.xy] = float2(shape, detail);
}
