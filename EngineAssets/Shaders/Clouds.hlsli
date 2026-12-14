// 雲の層の濃さ（9e2w の b）。空（Sky.hlsli）と雲の影（CloudShadow.hlsli）が同じ式で、雲の模様の絵（CloudNoiseCS.hlsl が作る R8G8）を引く。
// 式は自作（FW12-LIB-002）。サンプラーを使わず、絵の端でつないで（巻いて）双線形で読む（どのルートシグネチャからも呼べる）。

#ifndef ENGINE_CLOUDS_HLSLI
#define ENGINE_CLOUDS_HLSLI

// 雲の量を、模様の削る高さに直す: 量 0 で 1（どこも雲にならない）、量 1 でこの値（ほぼ一面が雲）。濃さの立ち上がりの幅
static const float CLOUD_OVERCAST_THRESHOLD = 0.15f;
static const float CLOUD_EDGE_WIDTH = 0.25f;
// 細かい凹凸の大きさ（形の何倍の細かさで引くか）と、縁を削る強さ
static const float CLOUD_DETAIL_FREQUENCY = 3.7f;
static const float2 CLOUD_DETAIL_OFFSET = float2(0.37f, 0.71f); // 形の模様と重ならないように、細かい凹凸の位置をずらす
static const float CLOUD_DETAIL_EROSION = 0.3f;
// 濃さから不透明さへの係数（不透明さ = 1 − exp(−濃さ × 厚さ × この値)）
static const float CLOUD_OPACITY_SCALE = 3.0f;

// 雲の模様を、絵の端でつないで双線形で引く。uv は模様の 1 枚 = 1
float2 SampleCloudNoise(Texture2D<float2> noise, float2 uv)
{
    uint width;
    uint height;
    noise.GetDimensions(width, height);
    const int2 size = int2((int)width, (int)height);
    const float2 position = frac(uv) * float2(size) - 0.5f;
    const float2 base = floor(position);
    const float2 weight = position - base;
    const int2 low = ((int2)base + size) % size;
    const int2 high = (low + 1) % size;
    const float2 bottom = lerp(noise.Load(int3(low.x, low.y, 0)), noise.Load(int3(high.x, low.y, 0)), weight.x);
    const float2 top = lerp(noise.Load(int3(low.x, high.y, 0)), noise.Load(int3(high.x, high.y, 0)), weight.x);
    return lerp(bottom, top, weight.y);
}

// 雲の形だけの濃さ（0〜1。細かい凹凸で削らない。陰を作る歩みと雲の影が使う軽い形）
float EvaluateCloudShapeDensity(Texture2D<float2> noise, float2 uv, float coverage)
{
    const float threshold = lerp(1.0f, CLOUD_OVERCAST_THRESHOLD, coverage);
    return saturate((SampleCloudNoise(noise, uv).r - threshold) / CLOUD_EDGE_WIDTH);
}

// 雲の濃さ（0〜1）。coverage は雲の量（0〜1。0 ならどこも 0）
float EvaluateCloudDensity(Texture2D<float2> noise, float2 uv, float coverage)
{
    const float2 shape = SampleCloudNoise(noise, uv);
    const float threshold = lerp(1.0f, CLOUD_OVERCAST_THRESHOLD, coverage);
    float density = saturate((shape.r - threshold) / CLOUD_EDGE_WIDTH);
    [branch]
    if (density <= 0.0f)
    {
        return 0.0f;
    }
    // 縁を細かい凹凸で削る（濃い所ほど削らない）
    const float detail = SampleCloudNoise(noise, uv * CLOUD_DETAIL_FREQUENCY + CLOUD_DETAIL_OFFSET).g;
    return saturate(density - detail * CLOUD_DETAIL_EROSION * (1.0f - density));
}

// 雲の不透明さ（0〜1）。thickness は雲の厚さの欄
float GetCloudOpacity(float density, float thickness)
{
    return 1.0f - exp(-density * thickness * CLOUD_OPACITY_SCALE);
}

#endif // ENGINE_CLOUDS_HLSLI
