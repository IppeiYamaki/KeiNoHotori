// 空の式。前もって作った大気の表（AtmosphereTables。9e2w の a③）を引いて空と地面の色（EvaluateSkyRadiance）を出し、太陽の円とその周りの光（AddSkySunDisk）、
// 新しい空の星と月（AddSkyCelestial）を足す。値は SkyBuffer（b7）から読み、色は線形の値。古い空の式（大気の散乱の簡易形）は 9e2w の a⑥ で消した。
// 空のピクセルシェーダー（SkyPS.hlsl）が画素ごとに呼ぶ。ddx も clip も使わないので、どのシェーダーの段からも呼べる（環境の光を作る計算シェーダーも、同じ式で空を評価する）。

#ifndef ENGINE_SKY_HLSLI
#define ENGINE_SKY_HLSLI

#include "Common.hlsli"
// 大気の式の半径は、SkyBuffer の欄を読む（表を作ったときの値。AtmosphereTables::ApplyToSkyConstants が書く）
#define ATMOSPHERE_GROUND_RADIUS g_skyAtmosphereGroundRadius
#define ATMOSPHERE_VIEW_RADIUS g_skyAtmosphereViewRadius
#include "Atmosphere.hlsli"
#include "Clouds.hlsli"

// 太陽の Mie の位相の非対称の値 g と g の 2 乗
static const float SKY_MIE_G = -0.990f;
static const float SKY_MIE_G2 = 0.9801f;
// 位相の分母の下限（0 で割らない）
static const float SKY_MIE_PHASE_MIN_DENOMINATOR = 1.0e-4f;
// 新しい空で、太陽の円の周りの光を消す、太陽の高さの幅（地平線の下のこの高さで 0）
static const float SKY_SUN_FADE_WIDTH = 0.02f;
// 星（9e2w の a④）: 立方体の 1 面あたりの格子の数と、星が入る枡の割合、星の角の半径（ラジアン）
static const uint SKY_STAR_GRID = 220;
static const uint SKY_STAR_DENSITY = 9; // 256 分の 9 の枡に星を置く
static const float SKY_STAR_RADIUS = 0.0009f;
static const float SKY_STAR_MAX_RADIUS = 0.0022f; // 枡の余白（星が枡の外へはみ出さない）より小さい
// 星の回りの軸（天の北極。真上から傾けた向き）
static const float3 SKY_STAR_POLE = float3(0.0f, 0.8192f, 0.5736f);
// 月の見かけの半径（ラジアン）と、満ち欠けを決める固定の光の向き（円盤の座標）
static const float SKY_MOON_RADIUS = 0.018f;
static const float3 SKY_MOON_PHASE_LIGHT = float3(0.5298f, 0.2649f, 0.8054f);

// 雲の層（9e2w の b②）: 空の見え方の表と同じ太陽の明るさ（AtmosphereBuild.hlsli の ATMOSPHERE_SUN_ILLUMINANCE）、遠くの雲を空に溶かす距離（km）、
// 太陽へ進んで陰を作る歩数と 1 歩（km）、光の係数（太陽と周りの光）、前と後ろへの散り方（HG の g）
static const float SKY_CLOUD_SUN_ILLUMINANCE = 5.0f;
static const float SKY_CLOUD_FADE_START = 10.0f;
static const float SKY_CLOUD_FADE_END = 80.0f;
static const uint SKY_CLOUD_LIGHT_STEPS = 3;
static const float SKY_CLOUD_LIGHT_STEP = 0.2f;
// これより薄い雲（遠くで溶かした後）は、照らす計算を飛ばす
static const float SKY_CLOUD_MIN_ALPHA = 0.004f;
static const float SKY_CLOUD_SHADE_SCALE = 1.5f;
static const float SKY_CLOUD_SHADE_MIN = 0.3f; // 陰の下限（雲の中で何度も散る光で、厚い所も真っ暗にはならない）
static const float SKY_CLOUD_SUN_SCALE = 0.25f;
static const float SKY_CLOUD_MULTIPLE_SCALE = 0.06f; // 何度も散った光（向きによらない白さ）
static const float SKY_CLOUD_AMBIENT_SCALE = 2.0f;
static const float SKY_CLOUD_FORWARD_G = 0.6f;
static const float SKY_CLOUD_BACKWARD_G = -0.2f;

// Mie の位相（太陽の円とその周りの光）。分母の指数は、太陽の大きさから作った値（g_skySunPhaseExponent）
float GetMiePhase(float eyeCos, float eyeCos2)
{
    // 底は式の上で 0.0001 以上（eyeCos は −1〜0）。max は負の底の pow を避けるため（fxc が警告した）で、値は変えない
    const float base = max(1.0f + SKY_MIE_G2 - 2.0f * SKY_MIE_G * eyeCos, SKY_MIE_PHASE_MIN_DENOMINATOR);
    const float denominator = max(pow(base, g_skySunPhaseExponent), SKY_MIE_PHASE_MIN_DENOMINATOR);
    return 1.5f * ((1.0f - SKY_MIE_G2) / (2.0f + SKY_MIE_G2)) * (1.0f + eyeCos2) / denominator;
}

// 太陽の円の形（太陽との角の cos を集まりの値で累乗して、円を小さくする）
float GetSunAttenuation(float3 ray)
{
    const float focusedEyeCos = pow(saturate(dot(g_skySunDirection, ray)), g_skySunConvergence);
    return GetMiePhase(-focusedEyeCos, focusedEyeCos * focusedEyeCos);
}

// 新しい空（9e2w の a③）: 前もって作った空の見え方の表を引く。mieScatter は太陽の円に掛ける値で、視線の透過率に今の Mie の定数を掛ける（太陽の円の形は今の式のまま）。
// 地面に当たる向きの透過率は 0 で、太陽の円は出ない。太陽が地平線より下なら、太陽の円の周りの光も消す（a④。夜に太陽の側の地平線が光らない）。
// 月が on なら、月の向きの表（太陽の表と同じ式で、光源だけが月）を足す（環境の光にも入る）
float3 EvaluateAtmosphereSkyRadiance(float3 ray, out float3 mieScatter)
{
    Texture2D<float4> skyView = ResourceDescriptorHeap[g_skyAtmosphereViewIndex];
    Texture2D<float4> transmittance = ResourceDescriptorHeap[g_skyAtmosphereTransmittanceIndex];
    const float viewRadius = ATMOSPHERE_VIEW_RADIUS;
    mieScatter = float3(0.0f, 0.0f, 0.0f);
    if (!IsAtmosphereRayHittingGround(viewRadius, ray.y))
    {
        mieScatter = g_skyKmESun * SampleAtmosphereTable(transmittance, GetAtmosphereTransmittanceUv(viewRadius, ray.y)).rgb * saturate((g_skySunDirection.y + SKY_SUN_FADE_WIDTH) / SKY_SUN_FADE_WIDTH);
    }
    float3 radiance = SampleAtmosphereTable(skyView, GetAtmosphereSkyViewUv(ray, g_skySunDirection)).rgb;
    [branch]
    if (g_skyMoonScatter > 0.0f)
    {
        Texture2D<float4> moonView = ResourceDescriptorHeap[g_skyMoonViewIndex];
        radiance += g_skyMoonScatter * SampleAtmosphereTable(moonView, GetAtmosphereSkyViewUv(ray, g_skyMoonDirection)).rgb;
    }
    return g_skyExposure * radiance;
}

// 雲の層の色と不透明さ（9e2w の b②）
struct SkyCloud
{
    float3 color; // 露出を掛けた色
    float alpha;  // 不透明さ（遠くで空に溶かした後）
};

// Henyey-Greenstein の位相を 4π 倍した値（向きによらず散るなら 1）
float GetSkyCloudPhase(float cosine, float g)
{
    const float g2 = g * g;
    return (1.0f - g2) / pow(max(1.0f + g2 - 2.0f * g * cosine, 1e-4f), 1.5f);
}

// 視点（惑星の中心から上へ viewRadius）から ray の向きに、半径 layerRadius の球面（雲の層）までの距離（km。当たらなければ −1）
float GetSkyCloudDistance(float viewRadius, float3 ray, float layerRadius)
{
    const float b = viewRadius * ray.y;
    const float c = viewRadius * viewRadius - layerRadius * layerRadius;
    const float discriminant = b * b - c;
    if (discriminant < 0.0f)
    {
        return -1.0f;
    }
    const float root = sqrt(discriminant);
    // 層より下なら遠い方の交わり、上なら近い方（層へ向かうときだけ）
    const float distance = c < 0.0f ? -b + root : -b - root;
    return distance > 0.0f ? distance : -1.0f;
}

// 雲の 1 点が光源（向き lightDirection、明るさの倍率 illuminance）から受ける光。太陽へ数歩進んで陰を作り、層の高さでの透過率を掛ける
float3 EvaluateSkyCloudLight(Texture2D<float2> noise, Texture2D<float4> transmittance, float2 position, float3 up, float hitRadius, float3 ray, float3 lightDirection, float illuminance)
{
    const float lightUp = dot(up, lightDirection);
    // 光源の水平の向きへ、高さに対して進む（低い光源ほど遠くまで雲を通る。真横の手前で止める）
    const float2 stepOffset = lightDirection.xz / max(lightUp, 0.2f) * SKY_CLOUD_LIGHT_STEP;
    float shadowDensity = 0.0f;
    [unroll]
    for (uint i = 1; i <= SKY_CLOUD_LIGHT_STEPS; ++i)
    {
        shadowDensity += EvaluateCloudShapeDensity(noise, (position + stepOffset * (float)i) * g_skyCloudInvScale, g_skyCloudCoverage);
    }
    const float shade = lerp(SKY_CLOUD_SHADE_MIN, 1.0f, exp(-shadowDensity / (float)SKY_CLOUD_LIGHT_STEPS * g_skyCloudThickness * SKY_CLOUD_SHADE_SCALE));
    const float cosine = dot(ray, lightDirection);
    const float phase = 0.5f * (GetSkyCloudPhase(cosine, SKY_CLOUD_FORWARD_G) + GetSkyCloudPhase(cosine, SKY_CLOUD_BACKWARD_G));
    return illuminance * ReadAtmosphereSunTransmittance(transmittance, hitRadius, lightUp) * (shade * phase * SKY_CLOUD_SUN_SCALE + SKY_CLOUD_MULTIPLE_SCALE);
}

// 雲の層（視線と高さ 1 枚の層の交わりで模様を引く）。雲の量が 0 か、表がまだ無いフレームと、層より下で地面に当たる視線は、雲なし
SkyCloud EvaluateSkyCloudLayer(float3 ray)
{
    SkyCloud cloud;
    cloud.color = float3(0.0f, 0.0f, 0.0f);
    cloud.alpha = 0.0f;
    [branch]
    if (g_skyCloudCoverage <= 0.0f || g_skyAtmosphereEnabled == 0)
    {
        return cloud;
    }
    const float viewRadius = ATMOSPHERE_VIEW_RADIUS;
    const float layerRadius = ATMOSPHERE_GROUND_RADIUS + g_skyCloudHeight;
    if (viewRadius < layerRadius && IsAtmosphereRayHittingGround(viewRadius, ray.y))
    {
        return cloud;
    }
    const float distance = GetSkyCloudDistance(viewRadius, ray, layerRadius);
    const float fade = 1.0f - smoothstep(SKY_CLOUD_FADE_START, SKY_CLOUD_FADE_END, distance);
    if (distance <= 0.0f || fade <= 0.0f)
    {
        return cloud;
    }
    // 交わりの点（惑星の中心が原点、カメラの真上が +Y）の水平の位置に、風とカメラのずれを足して模様を引く
    const float3 hit = float3(0.0f, viewRadius, 0.0f) + ray * distance;
    const float2 position = hit.xz + g_skyCloudOffset;
    Texture2D<float2> noise = ResourceDescriptorHeap[g_skyCloudNoiseIndex];
    const float density = EvaluateCloudDensity(noise, position * g_skyCloudInvScale, g_skyCloudCoverage);
    const float alpha = GetCloudOpacity(density, g_skyCloudThickness) * fade;
    if (alpha < SKY_CLOUD_MIN_ALPHA)
    {
        return cloud;
    }
    Texture2D<float4> transmittance = ResourceDescriptorHeap[g_skyAtmosphereTransmittanceIndex];
    Texture2D<float4> skyView = ResourceDescriptorHeap[g_skyAtmosphereViewIndex];
    const float hitRadius = length(hit);
    const float3 up = hit / hitRadius;
    float3 light = EvaluateSkyCloudLight(noise, transmittance, position, up, hitRadius, ray, g_skySunDirection, SKY_CLOUD_SUN_ILLUMINANCE);
    // 夜は月の光でも照らす（月の散乱の倍率は、太陽に対する月の明るさ）
    [branch]
    if (g_skyMoonScatter > 0.0f)
    {
        light += EvaluateSkyCloudLight(noise, transmittance, position, up, hitRadius, ray, g_skyMoonDirection, SKY_CLOUD_SUN_ILLUMINANCE * g_skyMoonScatter);
    }
    // 周りの光は、真上の空の明るさ（濃い所ほど内側が暗い）
    const float3 ambient = SampleAtmosphereTable(skyView, GetAtmosphereSkyViewUv(float3(0.0f, 1.0f, 0.0f), g_skySunDirection)).rgb * (SKY_CLOUD_AMBIENT_SCALE * (1.0f - 0.5f * density));
    cloud.color = g_skyExposure * (light + ambient);
    cloud.alpha = alpha;
    return cloud;
}

// 空と地面の色（太陽の円は入れない。AddSkySunDisk が足す）。ray は長さ 1 の視線の向き。mieScatter は太陽の円に掛ける Mie の散乱。
// 表がまだ無いフレーム（g_skyAtmosphereEnabled が 0。作れなかったときも）は、空も地面も黒で、太陽の円も出さない（a⑥）
// cloudAlpha は雲の層の不透明さ（星と月を隠す。b②）。雲は太陽の円も隠す
float3 EvaluateSkyRadiance(float3 ray, out float3 mieScatter, out float cloudAlpha)
{
    cloudAlpha = 0.0f;
    [branch]
    if (g_skyAtmosphereEnabled == 0)
    {
        mieScatter = float3(0.0f, 0.0f, 0.0f);
        return float3(0.0f, 0.0f, 0.0f);
    }
    float3 radiance = EvaluateAtmosphereSkyRadiance(ray, mieScatter);
    const SkyCloud cloud = EvaluateSkyCloudLayer(ray);
    [branch]
    if (cloud.alpha > 0.0f)
    {
        radiance = lerp(radiance, cloud.color, cloud.alpha);
        mieScatter *= 1.0f - cloud.alpha;
        cloudAlpha = cloud.alpha;
    }
    return radiance;
}

float3 EvaluateSkyRadiance(float3 ray, out float3 mieScatter)
{
    float cloudAlpha;
    return EvaluateSkyRadiance(ray, mieScatter, cloudAlpha);
}

// 空と地面の色（太陽の円に使う Mie の散乱を捨てる形）。空から作る環境の光（9e1c）の計算シェーダーは、この形だけを呼ぶ。
// この形が読む SkyBuffer の欄は、g_skySunDirection、g_skyExposure と、雲の層の欄（b④。ずれは比べない）と、表を読める印の g_skyAtmosphereEnabled と表の番号（中身が変わると g_skyAtmosphereRevision が増える）、月の散乱の g_skyMoonDirection と
// g_skyMoonScatter（a④）、半径の g_skyAtmosphereGroundRadius と g_skyAtmosphereViewRadius（変わると表を作り直すので、版で追う）で、太陽の円の 4 つ（g_skyKmESun、g_skySunPhaseExponent、g_skySunColor、g_skySunConvergence）と、星・月の円盤・暗い所の下限は読まない。C++ の IsSameSkyEnvironment
// （SkyPass.cpp）は、これらの欄だけを比べて環境の光を作り直すかを決めるので、読む欄を変えたら、同じコミットでその比べも直す
float3 EvaluateSkyRadiance(float3 ray)
{
    float3 mieScatter;
    return EvaluateSkyRadiance(ray, mieScatter);
}

// 太陽の円とその周りの光を color に足す（視線の高さが正の向きだけ。太陽が地平線の近くにあると、円と周りの光は地平線で切れる）。露出は掛けない。
// mieScatter は、同じ向きの EvaluateSkyRadiance が出した値
void AddSkySunDisk(float3 ray, float3 mieScatter, inout float3 color)
{
    [branch]
    if (ray.y > 0.0f)
    {
        color += g_skySunColor * saturate(mieScatter) * GetSunAttenuation(ray);
    }
}

// 以下は星と月（9e2w の a④。式は自作。FW12-LIB-002）。空のピクセルシェーダーだけが呼ぶ（環境の光には入れない）
// 枡の番号から 32 ビットのハッシュを作る
uint HashSkyCell(uint a, uint b, uint c)
{
    uint h = a * 73856093u ^ b * 19349663u ^ c * 83492791u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    h *= 0x2f6e2b1u;
    return h ^ (h >> 16);
}

// ハッシュを 0〜1 の値にして、次のハッシュへ進める
float NextSkyRandom(inout uint h)
{
    h = h * 0x9e3779b1u + 0x7f4a7c15u;
    return (float)((h ^ (h >> 15)) & 0xffffu) / 65535.0f;
}

// 手続きの星。向きを立方体の 6 面の格子に分け、枡ごとに多くても 1 つの星を、枡の内側（余白の中）に置く。星は枡をはみ出さないので、隣の枡を見なくてよい
float3 EvaluateSkyStars(float3 ray, float pixelAngle)
{
    // 天の北極のまわりに回す（Rodrigues の式）
    const float3 rotated = ray * g_skyStarRotationCos + cross(SKY_STAR_POLE, ray) * g_skyStarRotationSin + SKY_STAR_POLE * dot(SKY_STAR_POLE, ray) * (1.0f - g_skyStarRotationCos);
    const float3 absolute = abs(rotated);
    uint face;
    float major;
    float2 uv;
    if (absolute.x >= absolute.y && absolute.x >= absolute.z)
    {
        face = rotated.x > 0.0f ? 0u : 1u;
        major = rotated.x;
        uv = rotated.yz / absolute.x;
    }
    else if (absolute.y >= absolute.z)
    {
        face = rotated.y > 0.0f ? 2u : 3u;
        major = rotated.y;
        uv = rotated.xz / absolute.y;
    }
    else
    {
        face = rotated.z > 0.0f ? 4u : 5u;
        major = rotated.z;
        uv = rotated.xy / absolute.z;
    }
    const float grid = (float)SKY_STAR_GRID;
    const uint2 cell = min((uint2)floor((uv * 0.5f + 0.5f) * grid), uint2(SKY_STAR_GRID - 1u, SKY_STAR_GRID - 1u));
    uint h = HashSkyCell(cell.x, cell.y, face);
    if ((h & 0xffu) >= SKY_STAR_DENSITY)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    // 星の位置（枡の真ん中の半分の範囲）を、同じ面の向きへ戻す
    const float2 jitter = float2(NextSkyRandom(h), NextSkyRandom(h)) * 0.5f + 0.25f;
    const float2 starUv = (float2(cell) + jitter) / grid * 2.0f - 1.0f;
    const float majorSign = major > 0.0f ? 1.0f : -1.0f;
    float3 star;
    if (face < 2u)
    {
        star = float3(majorSign, starUv.x, starUv.y);
    }
    else if (face < 4u)
    {
        star = float3(starUv.x, majorSign, starUv.y);
    }
    else
    {
        star = float3(starUv.x, starUv.y, majorSign);
    }
    const float3 offset = normalize(star) - rotated;
    // 画素より小さくならない幅にして、広げた分だけ暗くする（カメラが動いても星がちらつかない）
    const float radius = clamp(pixelAngle * 0.9f, SKY_STAR_RADIUS, SKY_STAR_MAX_RADIUS);
    const float shape = exp(-dot(offset, offset) / (radius * radius)) * (SKY_STAR_RADIUS * SKY_STAR_RADIUS) / (radius * radius);
    // 明るさは暗い星が多く、明るい星が少ない分布にする
    const float magnitude = NextSkyRandom(h);
    const float brightness = 0.04f + 3.0f * magnitude * magnitude * magnitude * magnitude * magnitude * magnitude * magnitude * magnitude;
    // 色は赤みから青みまで少しだけ振る
    const float temperature = NextSkyRandom(h);
    const float3 tint = lerp(float3(1.0f, 0.82f, 0.66f), float3(0.74f, 0.85f, 1.0f), temperature);
    // ほんの少しのきらめき
    const float speed = 1.5f + 3.0f * NextSkyRandom(h);
    const float twinkle = 1.0f + 0.14f * sin(g_time * speed + 6.2831853f * NextSkyRandom(h));
    return tint * (brightness * shape * twinkle);
}

// 2D の値のノイズ（月の模様）
float EvaluateSkyValueNoise(float2 position)
{
    const float2 base = floor(position);
    const float2 fraction = position - base;
    const float2 weight = fraction * fraction * (3.0f - 2.0f * fraction);
    const int2 cell = (int2)base;
    const float a = (float)(HashSkyCell((uint)cell.x, (uint)cell.y, 7u) & 0xffffu) / 65535.0f;
    const float b = (float)(HashSkyCell((uint)(cell.x + 1), (uint)cell.y, 7u) & 0xffffu) / 65535.0f;
    const float c = (float)(HashSkyCell((uint)cell.x, (uint)(cell.y + 1), 7u) & 0xffffu) / 65535.0f;
    const float d = (float)(HashSkyCell((uint)(cell.x + 1), (uint)(cell.y + 1), 7u) & 0xffffu) / 65535.0f;
    return lerp(lerp(a, b, weight.x), lerp(c, d, weight.x), weight.y);
}

// 月の円盤と周りの薄い光の輪。outMask は円盤が星を隠す割合
float3 EvaluateSkyMoon(float3 ray, float pixelAngle, out float outMask)
{
    outMask = 0.0f;
    const float cosine = dot(ray, g_skyMoonDirection);
    if (cosine <= 0.0f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    // 光の輪（中心から離れるほど薄い 2 段）
    const float angle = sqrt(max(2.0f * (1.0f - cosine), 0.0f));
    const float3 halo = float3(0.80f, 0.86f, 1.0f) * (0.05f * exp(-angle / 0.05f) + 0.006f * exp(-angle / 0.28f));
    // 円盤の座標（月の向きに垂直な 2 軸。月が真上でも軸が決まるように、基準の向きを替える）
    const float3 reference = abs(g_skyMoonDirection.y) < 0.99f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    const float3 right = normalize(cross(reference, g_skyMoonDirection));
    const float3 up = cross(g_skyMoonDirection, right);
    const float2 disk = float2(dot(ray, right), dot(ray, up)) / SKY_MOON_RADIUS;
    const float distance = length(disk);
    const float edge = max(pixelAngle / SKY_MOON_RADIUS, 0.01f);
    outMask = 1.0f - smoothstep(1.0f - edge, 1.0f + edge, distance);
    if (outMask <= 0.0f)
    {
        return halo;
    }
    // 球の法線で、固定の向きの光の満ち欠けと、周縁の暗さを作る
    const float2 clamped = disk / max(distance, 1.0f);
    const float3 normal = float3(clamped, sqrt(saturate(1.0f - dot(clamped, clamped))));
    const float phase = smoothstep(-0.04f, 0.18f, dot(normal, SKY_MOON_PHASE_LIGHT));
    // 手続きの模様（大きな海と細かいむら）
    const float large = EvaluateSkyValueNoise(clamped * 2.3f + float2(3.7f, 1.3f));
    const float small = EvaluateSkyValueNoise(clamped * 7.0f + float2(9.1f, 4.2f));
    const float pattern = 0.62f + 0.38f * smoothstep(0.28f, 0.68f, large * 0.72f + small * 0.28f);
    const float3 surface = float3(1.0f, 0.97f, 0.90f) * (pattern * phase * (0.75f + 0.25f * normal.z));
    return halo + surface * outMask;
}

// 新しい空の暗い所の下限の青み、星、月を color に足す（表がまだ無いフレームは何もしない）。cloudAlpha は雲の層の不透明さ（星と月を隠す）。pixelAngle は 1 画素の角の大きさ。
// 星は空の明るさで消え（昼は見えない）、地平の近くで薄く、大気の透過率を掛ける。月は昼も薄く見える
void AddSkyCelestial(float3 ray, float pixelAngle, float cloudAlpha, inout float3 color)
{
    [branch]
    if (g_skyAtmosphereEnabled == 0)
    {
        return;
    }
    const float luminance = dot(color, float3(0.2126f, 0.7152f, 0.0722f));
    const float3 skyColor = color;
    color += g_skyExposure * g_skyNightFloor * exp(-luminance / 0.03f);
    const float viewRadius = ATMOSPHERE_VIEW_RADIUS;
    [branch]
    if (IsAtmosphereRayHittingGround(viewRadius, ray.y) || (g_skyStarIntensity <= 0.0f && g_skyMoonDiskIntensity <= 0.0f))
    {
        return;
    }
    Texture2D<float4> transmittanceTable = ResourceDescriptorHeap[g_skyAtmosphereTransmittanceIndex];
    // 雲の層（b②）が星と月を隠す
    const float3 transmittance = SampleAtmosphereTable(transmittanceTable, GetAtmosphereTransmittanceUv(viewRadius, ray.y)).rgb * (1.0f - cloudAlpha);
    float moonMask = 0.0f;
    [branch]
    if (g_skyMoonDiskIntensity > 0.0f)
    {
        color += g_skyMoonDiskIntensity * transmittance * EvaluateSkyMoon(ray, pixelAngle, moonMask);
    }
    const float starVisibility = exp(-dot(skyColor, float3(0.2126f, 0.7152f, 0.0722f)) * 30.0f) * smoothstep(0.0f, 0.12f, ray.y) * (1.0f - moonMask);
    [branch]
    if (g_skyStarIntensity > 0.0f && starVisibility > 0.002f)
    {
        color += g_skyExposure * g_skyStarIntensity * starVisibility * transmittance * EvaluateSkyStars(ray, pixelAngle);
    }
}

#endif // ENGINE_SKY_HLSLI
