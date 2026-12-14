// 点光源とスポットの式のうち、cbuffer も画面の導関数も読まない部分（PunctualLights.hlsli と、パストレース（PathTraceCS.hlsl。Debug の「表示」の描き方。PT2）が
// 共有する。PunctualLights.hlsli は Common.hlsli を読むので、計算のルートシグネチャが b13 だけのパストレースからは読めないため、ここに分けた。式と値は移す前と同じ）。
// 入っている物: 光の記録 1 つの形（C++ の PunctualLightRecord と同じ並び。ShaderConstants.h）、減衰と光への向き。
// 関数は途中で return しない（FXC の頃からの書き方。PunctualLights.hlsli の注を見る）。
#ifndef ENGINE_PUNCTUAL_LIGHT_MATH_HLSLI
#define ENGINE_PUNCTUAL_LIGHT_MATH_HLSLI

// 光の記録 1 つの大きさ（バイト。float4 が 3 つと uint4 が 1 つ。C++ の PunctualLightRecord と同じ。ShaderConstants.h。並びを変えたら、同じコミットで、ここと PunctualLight と
// 読む所（PunctualLights.hlsli の LoadPunctualLightPS、PathTraceLighting.hlsli の LoadPathTraceLight）を直す）
static const uint PUNCTUAL_LIGHT_STRIDE = 64;
// 影の記録の番号の「無い」の印（C++ の kPunctualShadowNone。9e5b）
static const uint PUNCTUAL_SHADOW_NONE = 0xFFFFFFFFu;

// 光への向きを作るときの、距離の 2 乗の下限（光の中心の画素でも 0 で割らない。念のための守りで、減衰の割り算は d² + 1 なので 0 で割らない）
static const float PUNCTUAL_MIN_DISTANCE_SQ = 1e-8f;
// スポットの cos(内側) − cos(外側) の下限（内側が外側以上のスポットでも 0 で割らない。そのスポットは外側の所で、幅が cos で 1e-4（半角 30 度で
// 約 0.01 度）の硬い縁になる）
static const float PUNCTUAL_MIN_SPOT_COS_RANGE = 1e-4f;

// 点光源かスポット 1 つの値（光の記録を読んだ物）
struct PunctualLight
{
    float4 positionAndInvRangeSq;    // xyz ワールドの位置、w 1 / 範囲²
    float4 colorAndSpotCosOuter;     // xyz 色 × 強さ、w cos(外側の半角)。点光源は -2
    float4 directionAndSpotCosInner; // xyz 光の進む向き（長さ 1）、w cos(内側の半角)。点光源は -1
    uint4 indices;                   // x 影の記録の番号（影の無い光は PUNCTUAL_SHADOW_NONE。9e5b）、y 模様のテクスチャの SRV の枡の番号（無ければ PUNCTUAL_SHADOW_NONE）、z 模様の行列の記録の番号（b④）、w 空き
};

// 点光源かスポットの減衰と、画素から光への向き（toLight。長さ 1）。範囲の外は 0。
// 距離: 範囲の窓 saturate(1 − (d / 範囲)⁴)² ÷ (d² + 1)（光の中心で 1。範囲でなめらかに 0）。
// スポット: saturate((cos − cos外) ÷ max(cos内 − cos外, 1e-4))²（cos は、光の向きと、光から画素への向きの内積）。
//   点光源は cos外 = −2、cos内 = −1 なので、いつも 1。
float ComputePunctualAttenuationPS(PunctualLight light, float3 worldPosition, out float3 toLight)
{
    const float3 offset = light.positionAndInvRangeSq.xyz - worldPosition;
    const float distanceSquared = dot(offset, offset);
    toLight = offset * rsqrt(max(distanceSquared, PUNCTUAL_MIN_DISTANCE_SQ));
    const float factor = distanceSquared * light.positionAndInvRangeSq.w;
    const float window = saturate(1.0f - factor * factor);
    const float spotCosOuter = light.colorAndSpotCosOuter.w;
    const float spotCosInner = light.directionAndSpotCosInner.w;
    const float spot = saturate((dot(light.directionAndSpotCosInner.xyz, -toLight) - spotCosOuter) / max(spotCosInner - spotCosOuter, PUNCTUAL_MIN_SPOT_COS_RANGE));
    return (window * window) / (distanceSquared + 1.0f) * (spot * spot);
}

#endif // ENGINE_PUNCTUAL_LIGHT_MATH_HLSLI
