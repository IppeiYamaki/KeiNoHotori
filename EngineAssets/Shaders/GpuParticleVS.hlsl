// GPU の粒の土台（GpuParticlePass）を描く: 1 粒 = 1 つのインスタンス、4 頂点の帯。枠の全部を描き、空きの枠は画面の外へ出す（火の粉と同じ形）。
// 種類ごとの形（GpuParticles.hlsli の種類）:
// - 滴: 速さの向きに伸ばした、カメラを向く小さな板（PS が丸い水の粒にする）
// - しぶき: カメラを向く少し大きな板（PS が、残りの秒に合わせて外へ散る小さな粒をいくつか描く）
// - 雨（天気の見た目の w2）: 速さの向きに長く伸ばした、細い板（PS が薄い筋にする）
// - 雪（w2）: カメラを向く小さな板（PS が柔らかい丸にする）
// - 火の粉（w5）: 速さの向きに伸ばした細い筋（大きさは粒ごとにばらつき、冷えるにつれて縮む。粒ごとの速さでまたたく。PS が冷えていく色にする）
// - 滝つぼのしぶき（9e2w の c⑤）: 速さの向きに伸ばした板。遠くでは 1.5 画素より細くならないように太らせ、その分だけ薄くする（NearFade に入れる）
// - 滝つぼの霧（9e2w の c⑤）: カメラを向く大きな板（命の間に広がる。カメラの近くで薄くする）
// Common.hlsli は b7 に SkyBuffer を持つので読まず、使う分だけ同じ並びで書く（行列は Common.hlsli と同じ行優先）。
#pragma pack_matrix(row_major)

#include "GpuParticles.hlsli"

cbuffer FrameBuffer : register(b0)
{
    float4x4 g_viewProjection;
    float3 g_cameraPosition;
    float g_time;
    float3 g_lightDirection;
    float g_pixelSizePerDepth;
    float4 g_lightColor;
    float4 g_ambientColor;
};

cbuffer GpuParticleDrawBuffer : register(b7)
{
    uint g_gpParticlesIndex;            // 粒の列（生のバッファ）の SRV の枡の番号
    uint g_gpSoftPass;                  // 1 なら柔らかい縁の種類だけを描く 2 回目（色だけを置き、深度を読む）。0 ならそれ以外を描く 1 回目
    uint g_gpDepthIndex;                // 2 回目に読む 1 サンプルの場面の深度の SRV の枡の番号
    float g_gpMistScale;                // 霧の板の半径の倍率（内蔵の GPU は 0.7。W の問 c5-5 の A）
    uint2 g_gpDepthSize;                // 深度の大きさ（画素）
    float g_gpSoftRange;                // 柔らかい縁の幅（m。面からこの距離で濃さ 1）
    uint g_gpSoftInFirstPass;           // 1 なら、柔らかい縁の種類も 1 回目に深度で比べて描く（内蔵の GPU。柔らかい縁を使わない）
    float4x4 g_gpInverseViewProjection; // 深度から位置を戻す、この視点のビュー × 射影の逆
};

static const float GPU_PARTICLE_DRIP_RADIUS = 0.0035f;   // 滴の板の半分の幅（m）
static const float GPU_PARTICLE_DRIP_STRETCH = 0.012f;   // 速さ 1 m/秒あたりに伸ばす長さ（m）
static const float GPU_PARTICLE_SPLASH_RADIUS = 0.035f;  // しぶきの板の半分の大きさ（m）
static const float GPU_PARTICLE_RAIN_RADIUS = 0.006f;    // 雨の筋の半分の幅（m）
static const float GPU_PARTICLE_RAIN_STRETCH = 0.025f;   // 雨の筋を、速さ 1 m/秒あたりに伸ばす長さ（m）
static const float GPU_PARTICLE_SNOW_RADIUS = 0.02f;     // 雪の板の半分の大きさ（m）
static const float GPU_PARTICLE_EMBER_RADIUS = 0.05f;    // 火の粉の筋の半分の幅（m。遠くから見えるように。天気の見た目の w5）
static const float GPU_PARTICLE_EMBER_STRETCH = 0.02f;   // 火の粉の筋を、速さ 1 m/秒あたりに伸ばす半分の長さ（m。全長は速さ × 0.04 秒）
static const float GPU_PARTICLE_NEAR_FADE_START = 0.6f;  // 雨と雪を、カメラからこの距離（m）より近いと消す
static const float GPU_PARTICLE_NEAR_FADE_RANGE = 1.4f;  // そこから、この距離をかけて濃くする（m。カメラの前をかすめる粒が大きな丸に見えないように）
static const float GPU_PARTICLE_SPRAY_RADIUS = 0.03f;    // 滝つぼのしぶきの板の半分の幅（m）
static const float GPU_PARTICLE_SPRAY_STRETCH = 0.03f;   // しぶきを、速さ 1 m/秒あたりに伸ばす長さ（m）
static const float GPU_PARTICLE_SPRAY_MIN_PIXELS = 1.5f; // しぶきの板の半分の幅の下限（画素）
static const float GPU_PARTICLE_MIST_START_RADIUS = 0.8f; // 滝つぼの霧の板の半分の大きさ（m。生まれた時と、消える時）
static const float GPU_PARTICLE_MIST_END_RADIUS = 2.0f;
static const float GPU_PARTICLE_MIST_NEAR_FADE = 2.5f;    // 霧を、カメラからこの距離（m）まで近づくほど薄くする

struct VS_OUT
{
    float4 Position : SV_POSITION;
    float2 Corner : TEXCOORD0;                  // 板の中の位置（−1〜1）
    nointerpolation uint Kind : TEXCOORD1;      // 種類
    nointerpolation float Age : TEXCOORD2;      // 0 で生まれたて、1 で消える
    nointerpolation float Seed : TEXCOORD3;     // 0〜1 の乱数（しぶきの散り方）
    nointerpolation float3 Light : TEXCOORD4;   // 光の色（平行光源 + 環境光）
    nointerpolation float NearFade : TEXCOORD5; // カメラの近くで薄くする掛け値（雨と雪。火の粉はまたたきの掛け値。ほかは 1）
    float3 WorldPosition : TEXCOORD6;           // 板の上の位置（ワールド。PS が柔らかい縁の比べに使う。距離を混ぜると大きい板の真ん中で遠くなるので、位置を渡す）
};

static const float GPU_PARTICLE_CLOUD_RADIUS = 0.22f;     // 密なしぶきの板の半分の大きさ（m。粒ごとに 0.7〜1.6 倍。出どころの倍率を印から掛ける）
static const float GPU_PARTICLE_FOAM_START_RADIUS = 0.3f; // 泡の輪の半径（m。生まれた時と、消える時。粒ごとに 0.8〜1.3 倍）
static const float GPU_PARTICLE_FOAM_END_RADIUS = 1.4f;

// 霧の位相（前へ強く散らす。前向き g = 0.7 と後ろ向き g = −0.2 の Henyey-Greenstein を 0.8 : 0.2 で混ぜ、等方を 1 に直した値。上限 6）。
// cosTheta は、視線の向き（カメラ → 粒）と太陽へ向かう向きの内積（逆光で 1）
float ComputeMistPhase(float cosTheta)
{
    const float g1 = 0.7f;
    const float g2 = -0.2f;
    const float hg1 = (1.0f - g1 * g1) / pow(max(1.0f + g1 * g1 - 2.0f * g1 * cosTheta, 1.0e-4f), 1.5f);
    const float hg2 = (1.0f - g2 * g2) / pow(max(1.0f + g2 * g2 - 2.0f * g2 * cosTheta, 1.0e-4f), 1.5f);
    return min(0.8f * hg1 + 0.2f * hg2, 6.0f);
}

VS_OUT main(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    ByteAddressBuffer particles = ResourceDescriptorHeap[g_gpParticlesIndex];
    const float4 first = asfloat(particles.Load4(instanceId * GPU_PARTICLE_STRIDE));
    const uint4 second = particles.Load4(instanceId * GPU_PARTICLE_STRIDE + 16u);
    VS_OUT output;
    const float2 corner = float2(((vertexId >> 1) & 1) * 2.0f - 1.0f, (vertexId & 1) * 2.0f - 1.0f);
    output.Corner = corner;
    output.Kind = GetGpuParticleKind(second.w);
    output.Seed = frac(instanceId * 0.6180339f);
    output.Light = g_lightColor.rgb * 0.6f + g_ambientColor.rgb;
    output.NearFade = 1.0f;
    output.WorldPosition = float3(0.0f, 0.0f, 0.0f);
    // 柔らかい縁の種類は 2 回目の描画だけ、それ以外は 1 回目だけで描く（描かない方は、空きの枠と同じく画面の外へ出す）
    const bool isDrawnInThisPass = IsGpuParticleSoftKind(output.Kind) ? (g_gpSoftPass != 0u || g_gpSoftInFirstPass != 0u) : (g_gpSoftPass == 0u);
    if (!(first.w > 0.0f) || !isDrawnInThisPass)
    {
        // 空きの枠は、画面の外へ出して描かない
        output.Position = float4(2.0f, 2.0f, 2.0f, 1.0f);
        output.Age = 1.0f;
        return output;
    }
    const float3 center = first.xyz;
    const float3 velocity = asfloat(second.xyz);
    output.Age = 1.0f - saturate(first.w / max(GetGpuParticleStartLife(second.w), 1.0e-3f));
    const float3 toCamera = normalize(g_cameraPosition - center);
    if (output.Kind == GPU_PARTICLE_KIND_WATERFALL_MIST || output.Kind == GPU_PARTICLE_KIND_SPRAY_CLOUD)
    {
        // 霧と密なしぶきの光: ふつうの照らし（0.5）に、逆光で明るく抜ける前方散乱の上乗せ（位相 × 0.25。上限で 1.5）を足す。環境光と、少し自分で光らせる分
        const float cosTheta = dot(-toCamera, -normalize(g_lightDirection));
        output.Light = g_lightColor.rgb * (0.5f + 0.25f * ComputeMistPhase(cosTheta)) + g_ambientColor.rgb * 0.8f + 0.03f;
    }
    if (output.Kind == GPU_PARTICLE_KIND_RAIN || output.Kind == GPU_PARTICLE_KIND_SNOW)
    {
        output.NearFade = saturate((distance(g_cameraPosition, center) - GPU_PARTICLE_NEAR_FADE_START) / GPU_PARTICLE_NEAR_FADE_RANGE);
    }
    float3 world;
    if (output.Kind == GPU_PARTICLE_KIND_EMBER)
    {
        // 大きさ: 大半は小さく（0.6 倍）、まれに大きい（1.6 倍）。冷えるにつれて半分まで縮む
        const float sizeSeed = frac(instanceId * 0.7548777f);
        const float size = (sizeSeed < 0.88f ? 0.6f : 1.6f) * (1.0f - 0.5f * output.Age);
        // またたき: 粒ごとに速さの違う明滅（0.4〜1.3 倍）
        const float twinkleRate = 8.0f + output.Seed * 12.0f;
        output.NearFade = 0.85f + 0.45f * sin(g_time * twinkleRate + output.Seed * 6.2831853f);
        // 形: 速さの向きに伸ばした細い筋（止まっていれば上）
        const float speed = length(velocity);
        const float3 along = speed > 1.0e-3f ? velocity / speed : float3(0.0f, 1.0f, 0.0f);
        float3 across = cross(along, toCamera);
        across = length(across) > 1.0e-3f ? normalize(across) : float3(1.0f, 0.0f, 0.0f);
        const float radius = GPU_PARTICLE_EMBER_RADIUS * size;
        const float halfLength = radius + speed * GPU_PARTICLE_EMBER_STRETCH;
        world = center + along * corner.y * halfLength + across * corner.x * radius;
    }
    else if (output.Kind == GPU_PARTICLE_KIND_WATER_DRIP || output.Kind == GPU_PARTICLE_KIND_RAIN || output.Kind == GPU_PARTICLE_KIND_WATERFALL_SPRAY)
    {
        // 長さの向きは速さ（止まっていれば上）。幅の向きは、それとカメラの向きに直交
        const bool isRain = output.Kind == GPU_PARTICLE_KIND_RAIN;
        const bool isSpray = output.Kind == GPU_PARTICLE_KIND_WATERFALL_SPRAY;
        float radius = isRain ? GPU_PARTICLE_RAIN_RADIUS : isSpray ? GPU_PARTICLE_SPRAY_RADIUS : GPU_PARTICLE_DRIP_RADIUS;
        if (isSpray)
        {
            // 遠くのしぶきは、画素より細くならないように太らせ、面積の比で薄くする（ちらつかない）
            const float minimum = GPU_PARTICLE_SPRAY_MIN_PIXELS * g_pixelSizePerDepth * distance(g_cameraPosition, center);
            output.NearFade = minimum > radius ? (radius / minimum) : 1.0f;
            radius = max(radius, minimum);
        }
        const float speed = length(velocity);
        const float3 along = speed > 1.0e-3f ? velocity / speed : float3(0.0f, 1.0f, 0.0f);
        float3 across = cross(along, toCamera);
        across = length(across) > 1.0e-3f ? normalize(across) : float3(1.0f, 0.0f, 0.0f);
        const float stretch = isRain ? GPU_PARTICLE_RAIN_STRETCH : isSpray ? GPU_PARTICLE_SPRAY_STRETCH : GPU_PARTICLE_DRIP_STRETCH;
        const float halfLength = radius + speed * stretch;
        world = center + along * corner.y * halfLength + across * corner.x * radius;
    }
    else if (output.Kind == GPU_PARTICLE_KIND_FOAM_RING)
    {
        // 泡の輪: 水平に寝かせた板が、命の間に広がる
        const float radius = lerp(GPU_PARTICLE_FOAM_START_RADIUS, GPU_PARTICLE_FOAM_END_RADIUS, sqrt(output.Age)) * (0.8f + 0.5f * output.Seed);
        world = center + float3(corner.x, 0.0f, corner.y) * radius;
    }
    else
    {
        // カメラを向く板（横はワールドの上と直交、縦は横とカメラの向きに直交）
        float3 right = cross(float3(0.0f, 1.0f, 0.0f), toCamera);
        right = length(right) > 1.0e-3f ? normalize(right) : float3(1.0f, 0.0f, 0.0f);
        const float3 up = cross(toCamera, right);
        float radius = output.Kind == GPU_PARTICLE_KIND_SNOW ? GPU_PARTICLE_SNOW_RADIUS : GPU_PARTICLE_SPLASH_RADIUS;
        if (output.Kind == GPU_PARTICLE_KIND_SPRAY_CLOUD)
        {
            radius = GPU_PARTICLE_CLOUD_RADIUS * (0.7f + 0.9f * frac(instanceId * 0.7548777f)) * (1.0f + 0.6f * output.Age) *
                     DecodeGpuParticleCloudSizeScale(GetGpuParticleFlags(second.w));
        }
        if (output.Kind == GPU_PARTICLE_KIND_WATERFALL_MIST)
        {
            radius = lerp(GPU_PARTICLE_MIST_START_RADIUS, GPU_PARTICLE_MIST_END_RADIUS, sqrt(output.Age)) * (0.75f + 0.5f * output.Seed) * g_gpMistScale;
            output.NearFade = saturate(distance(g_cameraPosition, center) / GPU_PARTICLE_MIST_NEAR_FADE);
        }
        world = center + (right * corner.x + up * corner.y) * radius;
    }
    output.WorldPosition = world;
    output.Position = mul(float4(world, 1.0f), g_viewProjection);
    return output;
}
