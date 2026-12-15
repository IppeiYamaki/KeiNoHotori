// 滝の幕のピクセルシェーダー（WaterPass。9e2w の c⑤）。式は自作（FW12-LIB-002）。
// 深度は置かず、場面の深度（多重サンプルなら WATERFALL_MULTISAMPLE を立てて Texture2DMS のサンプル 0）と比べて、物の後ろの画素を捨てる。
// 模様は「落ち口を出た時刻」（今の時刻 − 落ち口を出てからの秒）と横の距離の値のノイズ。同じ時刻に出た水は同じ模様のまま落ちるので、筋は落ちる速さで
// 流れ、下へ行くほど伸びる。下へ行くほど穴があいて砕け、白くなる。薄い所は写した色を少し屈折して透かし、白い所は太陽と空の光（頂点で計算した物）で照らす。
// アルファで混ぜる。値のノイズは 3 つ（内蔵の GPU で、大きな滝が画面を覆っても重くならないように）。

#include "Waterfall.hlsli"
#include "AtmosphereHaze.hlsli"

static const float WATERFALL_STREAK_WIDTH = 0.35f;     // 筋の模様の横の大きさ（m。倍率 1）
static const float WATERFALL_STREAK_RATE = 2.2f;       // 1 秒ごとに出た水の、模様の縦の目の数（倍率 1）
static const float WATERFALL_REFRACTION = 0.015f;      // 薄い所の屈折のずれ（画面の幅に対する割合）
static const float WATERFALL_TOP_FADE = 0.04f;         // 落ち口で薄くする秒
static const float WATERFALL_EDGE_FADE = 0.18f;        // 横の端で薄くする幅（横の位置の割合）
static const float WATERFALL_SUN_SHININESS = 60.0f;    // 薄い所のきらめきの鋭さ
static const float WATERFALL_THIN_THRESHOLD = 0.35f;   // 覆いの濃さ 0 のとき、模様の閾を上げる量（穴が増え、模様の高い所の筋だけが残る）
static const float WATERFALL_THIN_ALPHA = 0.4f;        // 覆いの濃さ 0 のときの、残った所の濃さの倍率

float LoadWaterfallSceneDepth(int2 pixel)
{
#if defined(WATERFALL_MULTISAMPLE)
    Texture2DMS<float> depthTexture = ResourceDescriptorHeap[GetWaterfallSceneDepthIndex()];
    return depthTexture.Load(pixel, 0);
#else
    Texture2D<float> depthTexture = ResourceDescriptorHeap[GetWaterfallSceneDepthIndex()];
    return depthTexture.Load(int3(pixel, 0));
#endif
}

// 格子の点のハッシュ（整数の掛け算。sin より軽い）
float WaterfallHash(float2 p)
{
    uint2 v = uint2(int2(p) + 32768);
    uint h = v.x * 1597334677u ^ v.y * 3812015801u;
    h = (h ^ (h >> 16)) * 2246822519u;
    return (float)(h >> 8) * (1.0f / 16777216.0f);
}

float WaterfallValueNoise(float2 p)
{
    const float2 base = floor(p);
    const float2 f = p - base;
    const float2 w = f * f * (3.0f - 2.0f * f);
    const float a = WaterfallHash(base);
    const float b = WaterfallHash(base + float2(1.0f, 0.0f));
    const float c = WaterfallHash(base + float2(0.0f, 1.0f));
    const float d = WaterfallHash(base + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, w.x), lerp(c, d, w.x), w.y);
}

float4 main(WaterfallVertexOut In) : SV_TARGET
{
    const int2 pixel = int2(In.Position.xy);
    if (LoadWaterfallSceneDepth(pixel) < In.Position.z)
    {
        discard; // 物の後ろ
    }
    const float amount = GetWaterfallAmount();
    const float scale = GetWaterfallStreakScale();
    const float layerSeed = (float)In.Layer * 37.3f;
    // 模様の位置: 横は距離、縦は落ち口を出た時刻（筋が落ちる速さで流れて伸びる）
    const float launchTime = GetWaterfallTime() - In.FallSeconds;
    const float2 q = float2(In.AcrossMeters / (WATERFALL_STREAK_WIDTH * scale), launchTime * (WATERFALL_STREAK_RATE / scale)) + layerSeed;
    const float coarse = WaterfallValueNoise(q);
    const float medium = WaterfallValueNoise(q * float2(2.7f, 1.9f) + 17.0f);
    const float fine = WaterfallValueNoise(q * float2(6.0f, 4.5f) + 31.0f);
    const float pattern = coarse * 0.55f + medium * 0.3f + fine * 0.15f;

    // 覆い: 量が多いほど詰まり、下へ行くほど砕けて穴があく（前の層は、もとから砕けている）
    const float breakup = smoothstep(0.3f, 1.0f, In.Fraction);
    const float layerBreak = In.Layer > 0 ? 0.25f : 0.0f;
    const float density = GetWaterfallDensity();
    const float threshold = lerp(0.18f, 0.55f, breakup) + layerBreak - amount * 0.25f + (1.0f - density) * WATERFALL_THIN_THRESHOLD;
    float coverage = smoothstep(threshold, threshold + 0.22f, pattern);
    // 横の端と落ち口で薄くする（端は模様で揺らす）
    const float edge = 1.0f - abs(In.AcrossRatio);
    coverage *= smoothstep(0.0f, WATERFALL_EDGE_FADE * (0.6f + 0.8f * medium), edge);
    coverage *= saturate(In.FallSeconds / WATERFALL_TOP_FADE);
    // 滝つぼの近くは白い泡の塊（細かい模様のまだら）
    coverage = max(coverage, smoothstep(0.85f, 1.0f, In.Fraction) * smoothstep(0.25f, 0.6f, fine) * 0.85f * edge);
    coverage *= In.Layer > 0 ? 0.6f : 1.0f;
    coverage *= lerp(WATERFALL_THIN_ALPHA, 1.0f, density); // 覆いの濃さ（1 なら今の見た目のまま）
    if (coverage <= 0.003f)
    {
        discard;
    }

    // 白さ: 落ち口は量が少ないほど透き通り、落ちるほど空気を含んで白くなる
    const float topWhiteness = lerp(0.2f, 0.45f, amount);
    const float whiteness = saturate(lerp(topWhiteness, 1.0f, smoothstep(0.0f, 0.55f, In.Fraction)) + fine * 0.15f);

    // 法線: 面の法線に、筋の横の傾きを足す。裏から見たら返す
    const float3 toCamera = normalize(g_cameraPosition - In.WorldPosition);
    const float slope = medium - coarse;
    float3 normal = normalize(In.Normal + GetWaterfallAcross() * (slope * 2.0f));
    normal = dot(normal, toCamera) < 0.0f ? -normal : normal;

    // 光: 太陽（雲の影）と周りの光（真上の空。空が無ければ環境光の色）。白い水は光を散らすので、包む形で照らし、太陽の逆から見ると透けて明るい
    const float3 toLight = -normalize(g_lightDirection);
    const float3 ambient = In.Ambient;
    const float3 sunLight = In.SunLight;
    const float wrap = saturate(dot(normal, toLight) * 0.5f + 0.5f);
    const float backLight = pow(saturate(dot(-toCamera, toLight)), 4.0f) * 0.6f;
    const float3 white = GetWaterfallColor() * (sunLight * (0.3f + 0.6f * wrap + backLight) + ambient);

    // 薄い所: 写した色を、法線で少しずらして透かす（ずらした先が幕より手前の物なら、ずらさない）
    Texture2D<float4> sceneColor = ResourceDescriptorHeap[GetWaterfallSceneColorIndex()];
    uint width;
    uint height;
    sceneColor.GetDimensions(width, height);
    const float2 size = float2((float)width, (float)height);
    int2 refractedPixel = clamp(int2((In.Position.xy / size + normal.xy * WATERFALL_REFRACTION) * size), int2(0, 0), int2(width, height) - 1);
    if (LoadWaterfallSceneDepth(refractedPixel) < In.Position.z)
    {
        refractedPixel = pixel;
    }
    const float3 behind = sceneColor.Load(int3(refractedPixel, 0)).rgb;
    const float3 halfVector = normalize(toLight + toCamera);
    const float3 glint = sunLight * (pow(saturate(dot(normal, halfVector)), WATERFALL_SUN_SHININESS) * 0.4f);
    const float3 glassy = behind * float3(0.82f, 0.9f, 0.9f) + glint + ambient * 0.08f;
    float3 color = lerp(glassy, white, whiteness);
    const float alpha = saturate(coverage * lerp(0.55f, 0.95f, whiteness));

    // 霞（メインの視点で、霞が on のときだけ）
    if (IsSceneAtmosphereHazeActive())
    {
        const AtmosphereHaze haze = EvaluateSceneAtmosphereHaze(In.Position.xy / size, In.WorldPosition - g_cameraPosition);
        color = ApplyAtmosphereHaze(color, haze, g_hazeExposure);
    }
    return float4(max(color, 0.0f), alpha);
}
