// Lit と Toon のピクセルシェーダーが共有する、段の付いた反射（スペキュラ）と N·V のリムの関数（どちらも、光と影の後の色に足す色を返す）。
// Material の印が off なら、描く部品が色を 0 にして書くので、どちらの関数も 0 を返す（足す前の色とビットまで同じ）。
// 関数は途中で return しない（FXC の頃からの書き方。fxc の Debug（/Od）が X4000 を出したため。Shadow.hlsli と同じ）。値は条件で選び、0 か 1 を掛けない（NaN × 0 は NaN）。
// 硬い段の境は、画面の上の値の変化（fwidth）から、1 画素ほどの幅でつなぐ（ComputeEdgeStepPS。9aa）。fwidth を使うので、ピクセルシェーダーだけが include する。
// 点光源とスポットのループの中では fwidth を呼ばず、隣の画素の値との差から幅を出す（ComputeSpecularFromPunctualLightColorPS。9e5a）。
#ifndef ENGINE_HIGHLIGHT_HLSLI
#define ENGINE_HIGHLIGHT_HLSLI

#include "Common.hlsli"
#include "PunctualLights.hlsli"

// 反射の段（pow(N·H, 強さ) を切る）。硬い段は 0.17〜0.18 でほぼ 0 か 1 に、やわらかい段は 0〜0.64 でなだらかに上がる
static const float SPECULAR_HARD_EDGE_MIN = 0.17f;
static const float SPECULAR_HARD_EDGE_MAX = 0.18f;
static const float SPECULAR_SOFT_EDGE_MAX = 0.64f;
// リムの段（pow(1 − |N·V|, 鋭さ) を切る）。硬い段は 0.4 で切り、やわらかい段は 0.2〜0.7 でなだらかに上がる
static const float RIM_HARD_EDGE = 0.4f;
static const float RIM_SOFT_EDGE_MIN = 0.2f;
static const float RIM_SOFT_EDGE_MAX = 0.7f;
// 半ベクトルが決まらない（光と視線がほぼ真逆）とみなす、L + V の長さの 2 乗
static const float HIGHLIGHT_MIN_HALF_LENGTH_SQ = 1e-12f;
// 硬い段の境をつなぐ幅（画面の上の値の変化 fwidth に掛ける倍率。1 で、境の前後を 1 画素ほどの幅でつなぐ。大きいほどやわらかい）
static const float HIGHLIGHT_EDGE_PIXEL_WIDTH = 1.0f;
// リムの硬い段の、境をつなぐ幅の半分の下限（値が画面の上で変わらない所で、幅 0 の smoothstep にしない）
static const float RIM_HARD_EDGE_MIN_HALF_WIDTH = 1e-5f;

// 値 value の段（境 edge）を、画面の上で 1 画素ほどの幅（valueWidth × HIGHLIGHT_EDGE_PIXEL_WIDTH）でなめらかにつなぐ（幅の半分は minHalfWidth より狭くしない）。
// valueWidth は、画面の上で 1 画素動いたときの value の変化（fwidth(value) か、fwidth を呼べない所では、隣の画素の値との差。PunctualLights.hlsli の
// ComputeNeighborWidthPS）。value が画素より細かく変わる所でも、段がぎざぎざにならない（多重サンプルは、ピクセルシェーダーを画素に 1 回しか
// 走らせないので、陰の中の段は消せない）
float ComputeEdgeStepWithWidthPS(float edge, float value, float valueWidth, float minHalfWidth)
{
    const float halfWidth = max(0.5f * HIGHLIGHT_EDGE_PIXEL_WIDTH * valueWidth, minHalfWidth);
    return smoothstep(edge - halfWidth, edge + halfWidth, value);
}

// ComputeEdgeStepWithWidthPS の、幅を fwidth(value) で求める形。
// fwidth は 2 × 2 の画素の組の差なので、画素ごとに分かれる if と、画素ごとに回数や中身が変わるループの中では呼ばない（呼ぶ側は、value を、描く物ごとに
// 決まる条件の中か、if の外で求めて渡す。点光源とスポットのループの中では ComputeEdgeStepWithWidthPS を使う）
float ComputeEdgeStepPS(float edge, float value, float minHalfWidth)
{
    return ComputeEdgeStepWithWidthPS(edge, value, fwidth(value), minHalfWidth);
}

// 1 つの光の、段を切る前の反射の値（Blinn-Phong の pow(N·H, 強さ)）。normal は長さ 1 のワールドの法線、worldPosition は画素のワールドの位置、
// toLight は画素から光への向き（長さ 1）。光の当たらない側（N·L <= 0）と、半ベクトルが決まらない画素は 0（画素ごとの条件は if にせず、値で選ぶ。
// 選ばれない方の値（rsqrt(0) の inf など）は使わない）。強さ（g_specularPower）が 0 より大きいときだけ呼ぶ（pow(0, 0) の値を選ばない）
float ComputeSpecularMaskPS(float3 normal, float3 worldPosition, float3 toLight)
{
    const float3 toEye = normalize(g_cameraPosition - worldPosition);
    const float3 halfSum = toLight + toEye;
    const float halfLengthSq = dot(halfSum, halfSum);
    const float normalDotHalf = halfLengthSq > HIGHLIGHT_MIN_HALF_LENGTH_SQ ? saturate(dot(normal, halfSum * rsqrt(halfLengthSq))) : 0.0f;
    return dot(normal, toLight) > 0.0f ? pow(normalDotHalf, g_specularPower) : 0.0f;
}

// 反射の値 mask（ComputeSpecularMaskPS）と、その画面の上の変化の幅 maskWidth から、足す色を作る。
// 硬い段は、0.17〜0.18 の幅か、画面の上で 1 画素ほどの幅の、広い方でつなぐ（光る所が小さく、元の値が画素より細かく変わる所で、段がぎざぎざにならない）。
// 足す色 = 反射の色 × 光の色 × 段 × 倍率
float3 ComputeSpecularFromMaskPS(float mask, float maskWidth, float3 lightColor, float3 specularColor, float scale)
{
    const float hard = ComputeEdgeStepWithWidthPS(0.5f * (SPECULAR_HARD_EDGE_MIN + SPECULAR_HARD_EDGE_MAX), mask, maskWidth, 0.5f * (SPECULAR_HARD_EDGE_MAX - SPECULAR_HARD_EDGE_MIN));
    const float soft = smoothstep(0.0f, SPECULAR_SOFT_EDGE_MAX, mask);
    return specularColor * lightColor * (lerp(hard, soft, g_specularSoftness) * scale);
}

// 平行光源の段の付いた反射（光のループの外で呼ぶ。段の境の幅を fwidth で求める）。toLight は画素から光への向き（長さ 1）、lightColor は光の色、
// scale は光の倍率（ComputeShadowPS の値。影の無い所で 1）。強さが 0 より大きく、色のどれかが 0 より大きいときだけ足す（どちらも、描く物ごとに決まる条件）。
// 反射の色は specularColor（Lit は cbuffer の線形の色、見た目の色で計算する Toon は見た目の色に戻した色。9e1）
float3 ComputeSpecularFromLightColorPS(float3 normal, float3 worldPosition, float3 toLight, float3 lightColor, float3 specularColor, float scale)
{
    float3 result = 0.0f;
    if (g_specularPower > 0.0f && !all(specularColor <= 0.0f))
    {
        const float mask = ComputeSpecularMaskPS(normal, worldPosition, toLight);
        result = ComputeSpecularFromMaskPS(mask, fwidth(mask), lightColor, specularColor, scale);
    }
    return result;
}

// 平行光源の段の付いた反射（反射の色は cbuffer の色。Lit が呼ぶ）
float3 ComputeSpecularFromLightPS(float3 normal, float3 worldPosition, float3 toLight, float3 lightColor, float scale)
{
    return ComputeSpecularFromLightColorPS(normal, worldPosition, toLight, lightColor, g_specularColor, scale);
}

// 点光源かスポット 1 つの段の付いた反射（光のループの中で呼ぶ。画面の微分を使わない。9e5a）。
// neighbors は、ループの外で作った隣の画素の法線と位置（MakePixelNeighborsPS）。段の境の幅は、隣の画素の法線と位置で反射の値を計算し直して、
// 自分の値との差から出す（fwidth に当たる値）。scale は光の倍率（減衰）
float3 ComputeSpecularFromPunctualLightColorPS(float3 normal, float3 worldPosition, float3 toLight, PixelNeighbors neighbors, PunctualLight light, float3 lightColor, float3 specularColor, float scale)
{
    float3 result = 0.0f;
    if (g_specularPower > 0.0f && !all(specularColor <= 0.0f))
    {
        const float mask = ComputeSpecularMaskPS(normal, worldPosition, toLight);
        const float maskX = ComputeSpecularMaskPS(neighbors.normalX, neighbors.worldPositionX, ComputeDirectionToPunctualLightPS(light, neighbors.worldPositionX));
        const float maskY = ComputeSpecularMaskPS(neighbors.normalY, neighbors.worldPositionY, ComputeDirectionToPunctualLightPS(light, neighbors.worldPositionY));
        result = ComputeSpecularFromMaskPS(mask, ComputeNeighborWidthPS(mask, maskX, maskY), lightColor, specularColor, scale);
    }
    return result;
}

// 点光源かスポット 1 つの段の付いた反射（反射の色は cbuffer の色。Lit が呼ぶ）
float3 ComputeSpecularFromPunctualLightPS(float3 normal, float3 worldPosition, float3 toLight, PixelNeighbors neighbors, PunctualLight light, float3 lightColor, float scale)
{
    return ComputeSpecularFromPunctualLightColorPS(normal, worldPosition, toLight, neighbors, light, lightColor, g_specularColor, scale);
}

// 平行光源の段の付いた反射（shadow は ComputeShadowPS の値。影の中では消える）。足す色 = 反射の色 × 光の色 × 段 × 影
float3 ComputeSpecularPS(float3 normal, float3 worldPosition, float shadow)
{
    return ComputeSpecularFromLightPS(normal, worldPosition, -g_lightDirection, g_lightColor.rgb, shadow);
}

// N·V のリム。normal と worldPosition は ComputeSpecularPS と同じ。裏の面（両面の Material）も表と同じに光るように、|N·V| を使う。
// 色のどれかが 0 より大きいときだけ足す。影と光の向きは見ない。足す色 = リムの色 × 光の色 × 段（色は引数。見た目の色で計算する Toon は、見た目の色に戻して渡す。9e1）
float3 ComputeRimColorPS(float3 normal, float3 worldPosition, float3 rimColor, float3 lightColor)
{
    float3 result = 0.0f;
    if (!all(rimColor <= 0.0f))
    {
        const float3 toEye = normalize(g_cameraPosition - worldPosition);
        const float rim = pow(saturate(1.0f - abs(dot(normal, toEye))), g_rimPower);
        // 硬い段は、0.4 の境を、画面の上で 1 画素ほどの幅でつなぐ（step のままだと、境がぎざぎざになる）
        const float hard = ComputeEdgeStepPS(RIM_HARD_EDGE, rim, RIM_HARD_EDGE_MIN_HALF_WIDTH);
        const float soft = smoothstep(RIM_SOFT_EDGE_MIN, RIM_SOFT_EDGE_MAX, rim);
        result = rimColor * lightColor * lerp(hard, soft, g_rimSoftness);
    }
    return result;
}

// N·V のリム（リムの色と光の色は cbuffer の色。Lit が呼ぶ）
float3 ComputeRimPS(float3 normal, float3 worldPosition)
{
    return ComputeRimColorPS(normal, worldPosition, g_rimColor, g_lightColor.rgb);
}

#endif // ENGINE_HIGHLIGHT_HLSLI
