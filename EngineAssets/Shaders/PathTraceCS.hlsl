// パストレースの計算シェーダー（PathTracePass が、パストレースの視点の後の束で、1 フレームに 1 サンプルずつ流す。PT0〜）。
// 画素の中でジッターしたカメラのレイを場面の TLAS に飛ばし、いちばん近い当たりの表面の値（PathTraceScene.hlsli）から、帯の「出す物」の値を作って
// 蓄積に足す（平均は PathTraceResolvePS が書く）。
// - 絵（PT3。計画の問 T23〜T28）: 経路。当たるたびに発光と、太陽・点・スポットの次イベント推定（影のレイ。PathTraceLighting.hlsli）を足し、BSDF
//   （エネルギーの表の形）で次の向きを引く。反射の上限まで、3 回目からロシアンルーレット。照り返しのレイが外れたら環境（キューブ × 強さか、環境光の色）、
//   カメラのレイが外れたら空（その視点の空が on なら空の式と太陽の円。off なら消す色）。光を当てない材質は基本色を返して経路を終える。
// - 絵の PT4（計画の問 T29〜T32）: 点とスポットは別名の表から候補を引いて 1 つに絞る（PathTraceLighting.hlsli）。環境の光が on なら、当たるたびに環境の累積和
//   （PathTraceEnvironment.hlsli）で向きを 1 つ引いて影のレイを飛ばし（次イベント推定）、BSDF のレイが外れたときの環境と 2 乗の重みで混ぜる（MIS）。
//   帯の「環境の引き方」で、次イベント推定だけ・BSDF だけにもできる（比べ用）。環境の光が off の一様な空は BSDF のレイだけ（問 T30）。発光面は PT5。
// - 光だけ（影なし。PT2。計画の問 T20・T22）: 基本色を灰色 0.5 にし、発光を足さず、影のレイを飛ばさない直接光（ラスターの「光だけ」と同じ形。光を当てない
//   材質は灰色 0.5）。外れたレイは、絵のカメラのレイと同じ（その視点の空が on なら空の式と太陽の円、off なら消す色。ラスターの「光だけ」も空を描く）。
// - 値（基本色・法線・頂点の法線・発光・金属・粗さ）: ラスターの材質の表示（MaterialDebugView.hlsli の ShadeMaterialDebugViewPS）と同じ式（法線と灰色の値は
//   SrgbToLinear(値)、色は線形のまま）。ポストエフェクトは C++ が外す。外れたレイは 0。
#include "PathTraceEnvironment.hlsli"
#include "PathTraceLighting.hlsli"
#include "Sky.hlsli"

// ロシアンルーレットを始める反射の番号（0 が 1 回目。3 回目から。計画の本文）と、残る確率の上限
static const uint PATH_TRACE_RUSSIAN_ROULETTE_START = 2;
static const float PATH_TRACE_RUSSIAN_ROULETTE_MAX = 0.95f;
// 乱数の次元（0・1 は画素の中の位置。反射ごとに 4 + 4 + 候補の数 + 1: 鏡面か拡散か、向きの 2 つ、ロシアンルーレット、環境の次イベント推定の 4 つ（PT4）、
// 点とスポットの候補と選び（PT4））
static const uint PATH_TRACE_DIMENSION_ENVIRONMENT = 4;
static const uint PATH_TRACE_DIMENSION_LIGHTS = 8;
static const uint PATH_TRACE_DIMENSIONS_PER_BOUNCE = PATH_TRACE_DIMENSION_LIGHTS + PATH_TRACE_LIGHT_CANDIDATE_COUNT + 1u;
static const uint PATH_TRACE_FIRST_BOUNCE_DIMENSION = 2;

// カメラのレイが外れたときの色（その視点の空が on なら空の式と太陽の円（星と月は PT6）。off なら消す色）
float3 EvaluatePathTraceCameraBackground(float3 direction)
{
    float3 color = g_ptBackground;
    if (g_ptSkyEnabled != 0u)
    {
        float3 mieScatter;
        color = EvaluateSkyRadiance(direction, mieScatter);
        AddSkySunDisk(direction, mieScatter, color);
        color = max(color, 0.0f);
    }
    return color;
}

// 照り返しのレイが外れたときの環境（ラスターと同じ入力。環境の光が on ならキューブのミップ 0 × 強さ（太陽の円は入っていないので、太陽は次イベント推定だけで
// 数える）、off なら環境光の色の一様な空。計画の問 T24）
float3 EvaluatePathTraceEnvironment(float3 direction)
{
    float3 color = g_ptAmbientColor;
    if (g_ptEnvironmentIntensity > 0.0f)
    {
        const TextureCube environment = ResourceDescriptorHeap[g_ptEnvironmentMapIndex];
        color = environment.SampleLevel(g_LinearClampSampler, direction, 0.0f).rgb * g_ptEnvironmentIntensity;
    }
    return color;
}

// 環境の累積和を使うか（環境の光が on で表があり、引き方が BSDF だけでない。PT4）
bool UsesPathTraceEnvironmentSampling()
{
    return g_ptEnvironmentTableEnabled != 0u && g_ptEnvironmentIntensity > 0.0f && g_ptEnvironmentSampling != PATH_TRACE_ENVIRONMENT_BSDF_ONLY;
}

// MIS の 2 乗の重み（自分の pdf と、もう一方の pdf）
float ComputePathTracePowerHeuristic(float pdf, float otherPdf)
{
    const float a = pdf * pdf;
    const float b = otherPdf * otherPdf;
    return a + b > 0.0f ? a / (a + b) : 0.0f;
}

// 当たりの点の、環境の次イベント推定（累積和で向きを 1 つ引き、影のレイ。MIS なら BSDF の pdf と 2 乗の重みで混ぜる。PT4）。isLastBounce は反射の上限の点
// （次の BSDF のレイを飛ばさないので、MIS でも重み 1。次イベント推定だけの形と平均がそろう）
float3 ShadePathTraceEnvironmentLight(PathTraceHit hit, float3 toEye, PathTraceBsdf bsdf, uint2 pixel, uint dimension, bool isLastBounce)
{
    const StructuredBuffer<float> table = ResourceDescriptorHeap[g_ptEnvironmentTableIndex];
    const float4 random = float4(PathTraceRandom(pixel, g_ptSampleIndex, dimension), PathTraceRandom(pixel, g_ptSampleIndex, dimension + 1u),
        PathTraceRandom(pixel, g_ptSampleIndex, dimension + 2u), PathTraceRandom(pixel, g_ptSampleIndex, dimension + 3u));
    float environmentPdf;
    const float3 toLight = SamplePathTraceEnvironmentDirection(table, random, environmentPdf);
    float3 result = 0.0f;
    if (environmentPdf > 0.0f)
    {
        const float3 bsdfValue = EvaluatePathTraceBsdf(bsdf, toEye, toLight);
        if (any(bsdfValue > 0.0f) &&
            !IsPathTraceOccluded(MakePathTraceShadowOrigin(hit.position, hit.faceNormal, toLight), toLight, PATH_TRACE_RAY_MAX_DISTANCE))
        {
            float weight = 1.0f;
            if (g_ptEnvironmentSampling == PATH_TRACE_ENVIRONMENT_MIS && !isLastBounce)
            {
                const float bsdfPdf = ComputePathTraceBsdfPdf(bsdf, toEye, toLight, ComputePathTraceSpecularProbability(bsdf, toEye));
                weight = ComputePathTracePowerHeuristic(environmentPdf, bsdfPdf);
            }
            result = bsdfValue * EvaluatePathTraceEnvironment(toLight) * (weight / environmentPdf);
        }
    }
    return result;
}

// 照り返しのレイが外れたときの環境の重み（BSDF の pdf bsdfPdf で引いた向き。MIS なら 2 乗の重み、次イベント推定だけなら 0、BSDF だけなら 1。PT4）
float GetPathTraceEnvironmentMissWeight(float3 direction, float bsdfPdf)
{
    float weight = 1.0f;
    if (UsesPathTraceEnvironmentSampling())
    {
        if (g_ptEnvironmentSampling == PATH_TRACE_ENVIRONMENT_NEXT_EVENT_ONLY)
        {
            weight = 0.0f;
        }
        else
        {
            const StructuredBuffer<float> table = ResourceDescriptorHeap[g_ptEnvironmentTableIndex];
            weight = ComputePathTracePowerHeuristic(bsdfPdf, GetPathTraceEnvironmentPdf(table, direction));
        }
    }
    return weight;
}

// 絵の経路（カメラのレイの origin と direction から、放射輝度を返す）
float3 TracePathTraceImage(uint2 pixel, float3 origin, float3 direction)
{
    float3 radiance = 0.0f;
    float3 throughput = 1.0f;
    float bsdfPdf = 0.0f; // 前の当たりで今の向きを引いた pdf（カメラのレイは 0。PT4）
    const bool usesEnvironmentSampling = UsesPathTraceEnvironmentSampling();
    [loop] for (uint bounce = 0u; ; ++bounce)
    {
        const PathTraceHit hit = TracePathTraceRay(origin, direction);
        if (!hit.isHit)
        {
            radiance += throughput * (bounce == 0u ? EvaluatePathTraceCameraBackground(direction)
                                                   : EvaluatePathTraceEnvironment(direction) * GetPathTraceEnvironmentMissWeight(direction, bsdfPdf));
            break;
        }
        const PathTraceSurface surface = hit.surface;
        if (surface.isUnlit)
        {
            radiance += throughput * surface.baseColor;
            break;
        }
        const float3 toEye = -direction;
        const PathTraceBsdf bsdf = MakePathTraceEnergyBsdf(surface, toEye);
        const uint dimension = PATH_TRACE_FIRST_BOUNCE_DIMENSION + bounce * PATH_TRACE_DIMENSIONS_PER_BOUNCE;
        float3 lighting = surface.emissive + ShadePathTraceSampledDirectLighting(hit, toEye, bsdf, pixel, dimension + PATH_TRACE_DIMENSION_LIGHTS);
        if (usesEnvironmentSampling)
        {
            lighting += ShadePathTraceEnvironmentLight(hit, toEye, bsdf, pixel, dimension + PATH_TRACE_DIMENSION_ENVIRONMENT, bounce >= g_ptMaxBounceCount);
        }
        radiance += throughput * lighting;
        if (bounce >= g_ptMaxBounceCount)
        {
            break;
        }
        const float3 random = float3(PathTraceRandom(pixel, g_ptSampleIndex, dimension), PathTraceRandom(pixel, g_ptSampleIndex, dimension + 1u),
            PathTraceRandom(pixel, g_ptSampleIndex, dimension + 2u));
        float3 nextDirection;
        const float3 weight = SamplePathTraceBsdf(bsdf, toEye, random, nextDirection, bsdfPdf);
        if (all(weight <= 0.0f))
        {
            break;
        }
        throughput *= weight;
        // ロシアンルーレット（残る確率は経路の重みの輝度。残ったら確率で割って、期待値を変えない）
        if (bounce >= PATH_TRACE_RUSSIAN_ROULETTE_START)
        {
            const float survival = min(dot(throughput, float3(0.2126f, 0.7152f, 0.0722f)), PATH_TRACE_RUSSIAN_ROULETTE_MAX);
            if (!(PathTraceRandom(pixel, g_ptSampleIndex, dimension + 3u) < survival))
            {
                break;
            }
            throughput /= survival;
        }
        origin = MakePathTraceShadowOrigin(hit.position, hit.faceNormal, nextDirection);
        direction = nextDirection;
    }
    return radiance;
}

// 光だけの出す物の基本色（ラスターの LIGHTING_ONLY_BASE_COLOR と同じ値。MaterialDebugView.hlsli）
static const float PATH_TRACE_LIGHTING_ONLY_BASE_COLOR = 0.5f;

// 当たった点から、絵でない出す物の値を作る（direction はレイの向き。絵は TracePathTraceImage）
float3 ShadePathTraceOutput(PathTraceHit hit, float3 direction)
{
    const bool isLightingOnly = g_ptOutput == PATH_TRACE_OUTPUT_LIGHTING_ONLY_NO_SHADOW;
    if (!hit.isHit)
    {
        return isLightingOnly ? EvaluatePathTraceCameraBackground(direction) : float3(0.0f, 0.0f, 0.0f);
    }
    const PathTraceSurface surface = hit.surface;
    float3 result = 0.0f;
    if (isLightingOnly)
    {
        // ラスターと同じ形の BSDF（PT2。単位の確かめ用）
        result = surface.isUnlit ? PATH_TRACE_LIGHTING_ONLY_BASE_COLOR.xxx
                                 : ShadePathTraceDirectLighting(hit, -direction, MakePathTraceBsdf(surface, PATH_TRACE_LIGHTING_ONLY_BASE_COLOR.xxx), false);
    }
    else if (g_ptOutput == PATH_TRACE_OUTPUT_BASE_COLOR)
    {
        result = surface.baseColor;
    }
    else if (g_ptOutput == PATH_TRACE_OUTPUT_NORMAL)
    {
        result = SrgbToLinear(surface.normal * 0.5f + 0.5f);
    }
    else if (g_ptOutput == PATH_TRACE_OUTPUT_VERTEX_NORMAL)
    {
        result = SrgbToLinear(surface.geometricNormal * 0.5f + 0.5f);
    }
    else if (g_ptOutput == PATH_TRACE_OUTPUT_EMISSIVE)
    {
        result = surface.emissive;
    }
    else if (g_ptOutput == PATH_TRACE_OUTPUT_METALLIC)
    {
        result = SrgbToLinear(surface.metallic.xxx);
    }
    else if (g_ptOutput == PATH_TRACE_OUTPUT_ROUGHNESS)
    {
        result = SrgbToLinear(saturate(surface.roughness).xxx);
    }
    return result;
}

[numthreads(PATH_TRACE_GROUP_SIZE, PATH_TRACE_GROUP_SIZE, 1)]
void main(uint3 dispatchId : SV_DispatchThreadID)
{
    const uint2 pixel = dispatchId.xy;
    if (pixel.x >= g_ptWidth || pixel.y >= g_ptHeight)
    {
        return;
    }
    // 画素の中の位置（箱のフィルター。0 番目のサンプルも揺らす）
    const float2 jitter = float2(PathTraceRandom(pixel, g_ptSampleIndex, 0u), PathTraceRandom(pixel, g_ptSampleIndex, 1u));
    const float2 uv = (float2(pixel) + jitter) / float2(g_ptWidth, g_ptHeight);
    // NDC（左上が (-1, 1)）の近い面と遠い面の点をビューへ戻し、ワールドの原点と向きにする（Ray::TryFromScreenPoint と同じ形。正射影でも正しい）
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 nearView = mul(float4(ndc, 0.0f, 1.0f), g_ptInverseProjection);
    const float4 farView = mul(float4(ndc, 1.0f, 1.0f), g_ptInverseProjection);
    const float3 nearPoint = nearView.xyz / nearView.w;
    const float3 origin = mul(float4(nearPoint, 1.0f), g_ptInverseView).xyz;
    const float3 direction = normalize(mul(float4(farView.xyz / farView.w - nearPoint, 0.0f), g_ptInverseView).xyz);
    float3 value = g_ptOutput == PATH_TRACE_OUTPUT_IMAGE ? TracePathTraceImage(pixel, origin, direction) : ShadePathTraceOutput(TracePathTraceRay(origin, direction), direction);
    // 有限でない値は足さない（0 にする。PT6 で数を数える）
    if (any(!isfinite(value)))
    {
        value = 0.0f;
    }
    // 蓄積（0 番目のサンプルは前の中身を読まない = やり直し）
    RWStructuredBuffer<float4> accumulation = ResourceDescriptorHeap[g_ptAccumulationUavIndex];
    const uint index = pixel.y * g_ptWidth + pixel.x;
    const float4 previous = g_ptSampleIndex == 0u ? float4(0.0f, 0.0f, 0.0f, 0.0f) : accumulation[index];
    accumulation[index] = float4(previous.rgb + value, previous.w + 1.0f);
}
