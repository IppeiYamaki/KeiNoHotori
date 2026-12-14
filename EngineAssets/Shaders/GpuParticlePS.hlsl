// GPU の粒の土台（GpuParticlePass）を描く: 滴は丸い水の粒（縁が濃く、中に光の点）、しぶきは外へ散って小さくなる粒をいくつか。どちらも薄い水色の半透明
// （アルファで混ぜる）。種類は GpuParticles.hlsli の値。
// 雨（天気の見た目の w2）は薄い白の筋、雪は柔らかい白い丸、火の粉（w5）は橙に光る点（HDR で 1 を超え、ブルームで光る）。
// 滝つぼのしぶき（9e2w の c⑤）は白い水の短い筋、滝つぼの霧は、やわらかく薄い白の丸（生まれてすぐ濃くなり、命の終わりへ薄れる）。
// Common.hlsli を読まないので、行列の並びをここで書く（C++ は転置せずに渡す。無いと、柔らかい縁が転置した行列で位置を戻す。DX11-HLSL-009）。
#pragma pack_matrix(row_major)

#include "GpuParticles.hlsli"

static const float3 GPU_PARTICLE_WATER_COLOR = float3(0.78f, 0.88f, 0.98f); // 水の色（光に掛ける）
static const uint GPU_PARTICLE_SPLASH_DROPLETS = 4;                         // しぶきの粒の数
static const float GPU_PARTICLE_SPLASH_SPREAD = 0.75f;                      // しぶきの粒が散る距離（板の大きさを 1 とした値）
static const float GPU_PARTICLE_SPLASH_DROPLET_RADIUS = 0.22f;              // しぶきの粒の生まれた時の半径（板の大きさを 1 とした値）
static const float3 GPU_PARTICLE_RAIN_COLOR = float3(0.85f, 0.9f, 1.0f);    // 雨の筋の色（光に掛ける）
static const float GPU_PARTICLE_RAIN_ALPHA = 0.4f;                          // 雨の筋の一番濃い所のアルファ
static const float3 GPU_PARTICLE_SPRAY_COLOR = float3(0.9f, 0.95f, 1.0f);   // 滝つぼのしぶきの色（光に掛ける）
static const float GPU_PARTICLE_SPRAY_ALPHA = 0.6f;                         // しぶきの一番濃い所のアルファ
static const float GPU_PARTICLE_MIST_ALPHA = 0.22f;                         // 滝つぼの霧の一番濃い所のアルファ
static const float GPU_PARTICLE_MIST_FADE_IN = 0.15f;                       // 霧が濃くなるまでの、命の割合
// 火の粉の冷えていく色（線形。露出の前の HDR。黒体の色に近い 4 色を、命の割合 0 → 1 で混ぜる。生まれたてだけブルームで強く光る）
static const float3 GPU_PARTICLE_EMBER_HOT = float3(8.0f, 7.0f, 4.0f);     // 白に近い黄
static const float3 GPU_PARTICLE_EMBER_WARM = float3(5.0f, 2.2f, 0.5f);    // 橙
static const float3 GPU_PARTICLE_EMBER_RED = float3(1.8f, 0.3f, 0.05f);    // 深い赤
static const float3 GPU_PARTICLE_EMBER_COOL = float3(0.5f, 0.06f, 0.02f);  // 暗い赤

// 火の粉の色（age は 0 で生まれたて、1 で消える）
float3 GetEmberColor(float age)
{
    if (age < 0.25f)
    {
        return lerp(GPU_PARTICLE_EMBER_HOT, GPU_PARTICLE_EMBER_WARM, age / 0.25f);
    }
    if (age < 0.6f)
    {
        return lerp(GPU_PARTICLE_EMBER_WARM, GPU_PARTICLE_EMBER_RED, (age - 0.25f) / 0.35f);
    }
    return lerp(GPU_PARTICLE_EMBER_RED, GPU_PARTICLE_EMBER_COOL, (age - 0.6f) / 0.4f);
}

cbuffer FrameBuffer : register(b0)
{
    float4x4 g_viewProjection;
    float3 g_cameraPosition;
    float g_time;
};

cbuffer GpuParticleDrawBuffer : register(b7)
{
    uint g_gpParticlesIndex;            // 粒の列（生のバッファ）の SRV の枡の番号
    uint g_gpSoftPass;                  // 1 なら柔らかい縁の種類だけを描く 2 回目（色だけを置き、深度を読む）。0 ならそれ以外を描く 1 回目
    uint g_gpDepthIndex;                // 2 回目に読む 1 サンプルの場面の深度の SRV の枡の番号
    float g_gpMistScale;                // 霧の板の半径の倍率（内蔵の GPU は 0.7。W の問 c5-5 の A）
    uint2 g_gpDepthSize;                // 深度の大きさ（画素）
    float g_gpSoftRange;                // 柔らかい縁の幅（m。面からこの距離で濃さ 1。泡の輪は GPU_PARTICLE_FOAM_SOFT_RANGE）
    uint g_gpSoftInFirstPass;           // 1 なら、柔らかい縁の種類も 1 回目に深度で比べて描く（内蔵の GPU。柔らかい縁を使わない）
    float4x4 g_gpInverseViewProjection; // 深度から位置を戻す、この視点のビュー × 射影の逆
};

static const float GPU_PARTICLE_CLOUD_ALPHA = 0.55f; // 密なしぶきの一番濃い所のアルファ
static const float GPU_PARTICLE_FOAM_ALPHA = 0.7f;   // 泡の輪の一番濃い所のアルファ
static const float GPU_PARTICLE_FOAM_SOFT_RANGE = 0.1f; // 泡の輪の柔らかい縁の幅（m。水は深度を書かず、輪は川底との距離で薄まるので、浅い水の上でも残るように、ほかより狭くする）

// 柔らかい縁: 画素の場面の深度から、カメラからの面の距離を戻し、この画素の板の位置までの距離との差で 0〜1（softRange の差で 1。面より奥の粒は 0。空は 1）
float ComputeSoftFade(float4 position, float3 worldPosition, float softRange)
{
    if (g_gpSoftPass == 0u)
    {
        return 1.0f; // 1 回目に深度で比べて描くとき（内蔵の GPU）は、縁を柔らかくしない
    }
    Texture2D<float> sceneDepth = ResourceDescriptorHeap[g_gpDepthIndex];
    const uint2 pixel = min(uint2(position.xy), g_gpDepthSize - 1u);
    const float depth = sceneDepth.Load(int3(pixel, 0));
    if (!(depth < 1.0f))
    {
        return 1.0f;
    }
    const float2 uv = (float2(pixel) + 0.5f) / float2(g_gpDepthSize);
    const float4 world = mul(float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f), g_gpInverseViewProjection);
    const float surfaceDistance = distance(g_cameraPosition, world.xyz / world.w);
    return smoothstep(0.0f, softRange, surfaceDistance - distance(g_cameraPosition, worldPosition));
}

// 細胞の模様（格子ごとの乱数の点への一番近い距離。0〜1 くらい）
float ComputeCellPattern(float2 p, float seed)
{
    const float2 cell = floor(p);
    float nearest = 1.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const float2 neighbor = cell + float2(x, y);
            const float2 jitter = frac(sin(float2(dot(neighbor, float2(127.1f, 311.7f)), dot(neighbor, float2(269.5f, 183.3f))) + seed * 17.0f) * 43758.5453f);
            nearest = min(nearest, length(p - neighbor - jitter));
        }
    }
    return nearest;
}

struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 Corner : TEXCOORD0;
    nointerpolation uint Kind : TEXCOORD1;
    nointerpolation float Age : TEXCOORD2;
    nointerpolation float Seed : TEXCOORD3;
    nointerpolation float3 Light : TEXCOORD4;
    nointerpolation float NearFade : TEXCOORD5;
    float3 WorldPosition : TEXCOORD6;
};

float4 main(PS_IN input) : SV_TARGET
{
    if (input.Kind == GPU_PARTICLE_KIND_RAIN)
    {
        // 横の真ん中と長さの真ん中ほど濃い、細い筋
        const float alpha = (1.0f - abs(input.Corner.x)) * (1.0f - input.Corner.y * input.Corner.y) * GPU_PARTICLE_RAIN_ALPHA;
        return float4(GPU_PARTICLE_RAIN_COLOR * input.Light, alpha * input.NearFade);
    }
    if (input.Kind == GPU_PARTICLE_KIND_WATERFALL_SPRAY)
    {
        const float alpha = (1.0f - abs(input.Corner.x)) * (1.0f - input.Corner.y * input.Corner.y) * GPU_PARTICLE_SPRAY_ALPHA * (1.0f - input.Age * input.Age);
        return float4(GPU_PARTICLE_SPRAY_COLOR * input.Light, alpha * input.NearFade);
    }
    if (input.Kind == GPU_PARTICLE_KIND_SPRAY_CLOUD)
    {
        // 密なしぶき: 柔らかい丸を、大きさの違う 2 層の細胞の模様で、命の割合で上がる閾値で削って消す
        const float r2 = dot(input.Corner, input.Corner);
        if (r2 > 1.0f)
        {
            discard;
        }
        const float cells = 0.6f * ComputeCellPattern(input.Corner * 2.5f, input.Seed) + 0.4f * ComputeCellPattern(input.Corner * 5.0f, input.Seed + 0.5f);
        const float erode = smoothstep(input.Age * 0.9f, input.Age * 0.9f + 0.25f, 1.0f - cells);
        const float alpha = (1.0f - r2) * erode * GPU_PARTICLE_CLOUD_ALPHA * ComputeSoftFade(input.Position, input.WorldPosition, g_gpSoftRange);
        return float4(GPU_PARTICLE_SPRAY_COLOR * input.Light, alpha);
    }
    if (input.Kind == GPU_PARTICLE_KIND_FOAM_RING)
    {
        // 泡の輪: 輪の帯を細胞の模様で途切れさせ、命の間に薄れる
        const float r = length(input.Corner);
        const float band = saturate(1.0f - abs(r - 0.72f) / 0.22f);
        const float broken = smoothstep(0.25f, 0.55f, ComputeCellPattern(input.Corner * 6.0f, input.Seed));
        const float alpha = band * broken * (1.0f - input.Age) * GPU_PARTICLE_FOAM_ALPHA * ComputeSoftFade(input.Position, input.WorldPosition, GPU_PARTICLE_FOAM_SOFT_RANGE);
        if (alpha <= 0.0f)
        {
            discard;
        }
        return float4(GPU_PARTICLE_SPRAY_COLOR * input.Light, alpha);
    }
    if (input.Kind == GPU_PARTICLE_KIND_WATERFALL_MIST)
    {
        const float r2 = dot(input.Corner, input.Corner);
        if (r2 > 1.0f)
        {
            discard;
        }
        const float soft = max(exp(-r2 * 3.0f) - 0.05f, 0.0f);
        const float life = saturate(input.Age / GPU_PARTICLE_MIST_FADE_IN) * (1.0f - input.Age);
        return float4(input.Light, soft * life * GPU_PARTICLE_MIST_ALPHA * input.NearFade * ComputeSoftFade(input.Position, input.WorldPosition, g_gpSoftRange));
    }
    if (input.Kind == GPU_PARTICLE_KIND_EMBER)
    {
        // 筋: 横の真ん中に芯、長さの両端へ細る（筋の板の中の位置 Corner は x が横、y が長さ）
        // 幅は長さの両端で細る（真ん中で 1、端で 0.3）ので、筋が四角く見えない
        const float along = abs(input.Corner.y);
        const float width = max(1.0f - along * 0.7f, 0.3f);
        const float across = abs(input.Corner.x) / width;
        const float alongFade = 1.0f - along * along;
        const float core = saturate(1.0f - across * 1.6f) * alongFade;
        if (core <= 0.0f)
        {
            discard;
        }
        // 最後の 2 割で薄くして消す。またたき（NearFade）を明るさに掛ける
        const float fadeOut = saturate((1.0f - input.Age) * 5.0f);
        return float4(GetEmberColor(input.Age) * input.NearFade, core * fadeOut);
    }
    if (input.Kind == GPU_PARTICLE_KIND_SNOW)
    {
        const float r2 = dot(input.Corner, input.Corner);
        if (r2 > 1.0f)
        {
            discard;
        }
        const float soft = 1.0f - r2;
        // 消える前の 2 割で薄くする（面に止まった雪が、ふっと消えないように）
        return float4(input.Light, soft * 0.9f * saturate((1.0f - input.Age) * 5.0f) * input.NearFade);
    }
    if (input.Kind == GPU_PARTICLE_KIND_WATER_DRIP)
    {
        const float r2 = dot(input.Corner, input.Corner);
        if (r2 > 1.0f)
        {
            discard;
        }
        // 縁ほど濃く（水の粒の縁の屈折で暗く見える形）、左上に小さな光の点
        const float rim = smoothstep(0.3f, 1.0f, r2);
        const float highlight = saturate(1.0f - length(input.Corner - float2(-0.35f, 0.4f)) * 3.0f);
        const float3 color = GPU_PARTICLE_WATER_COLOR * input.Light * (0.8f + 0.2f * rim) + input.Light * highlight;
        return float4(color, 0.65f + 0.25f * rim + 0.1f * highlight);
    }
    // しぶき: 散る向きは乱数で回し、上へ少し跳ねてから落ちる弧。残りの秒で小さく薄くなる
    float coverage = 0.0f;
    [unroll]
    for (uint i = 0; i < GPU_PARTICLE_SPLASH_DROPLETS; ++i)
    {
        const float angle = (input.Seed + (float)i / (float)GPU_PARTICLE_SPLASH_DROPLETS) * 6.2831853f;
        const float2 direction = float2(cos(angle), abs(sin(angle)) * 0.6f + 0.2f);
        const float2 center = direction * (input.Age * GPU_PARTICLE_SPLASH_SPREAD) + float2(0.0f, -input.Age * input.Age * 0.6f);
        const float radius = GPU_PARTICLE_SPLASH_DROPLET_RADIUS * (1.0f - input.Age * 0.7f);
        coverage = max(coverage, saturate(1.0f - length(input.Corner - center) / radius));
    }
    if (coverage <= 0.0f)
    {
        discard;
    }
    const float alpha = smoothstep(0.0f, 0.4f, coverage) * (1.0f - input.Age) * 0.8f;
    return float4(GPU_PARTICLE_WATER_COLOR * input.Light, alpha);
}
