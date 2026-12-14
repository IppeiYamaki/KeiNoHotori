// 手続きの空（SkyPass）のピクセルシェーダーの本体。視線の向きと太陽の向きから、大気の散乱の簡易形で、空、地平線、地面、太陽の色を画素ごとに計算する。
// 色は線形の値で計算して、そのまま場面の的に出す（9e1。地面の色は SkyPass が sRGB の式で線形に直して渡す）。1 を超える値は切らずに出す（場面の的に残り、
// ブルームが on なら光る）。式は Sky.hlsli（EvaluateSkyRadiance と AddSkySunDisk。9e1c の c① で移した。出どころの表示もそこにある）。
// 版は 2 つ（9e2w の d6）: SkyPS.hlsl（体積の雲なし。2D の層だけ）と SkyVolumetricPS.hlsl（ENGINE_VOLUMETRIC_CLOUDS を 1 にして、体積の雲の行進を入れる）。
// 体積の雲の行進を同じシェーダーに入れると、分岐に入らないフレームでもシェーダー全体が重くなる（内蔵の GPU で、雲なしの空が約 0.8 ms 重くなった。LT12 の
// reports/20261204_w_clouds_run26c_s3_s5.md）。SkyPass は、体積の雲の欄（g_skyVolumetricCloudsEnabled）が 0 でないフレームだけ、体積の雲の版の PSO を使う。

#ifndef ENGINE_VOLUMETRIC_CLOUDS
#define ENGINE_VOLUMETRIC_CLOUDS 0
#endif

#include "Sky.hlsli"
#if ENGINE_VOLUMETRIC_CLOUDS
#include "VolumetricClouds.hlsli"
#endif

struct PS_IN
{
    float4 Position : SV_POSITION;
    float3 ViewRay : TEXCOORD0; // カメラから画素へのワールドの向き（正規化していない。SkyVS の VS_OUT と同じ並び）
};

float4 main(PS_IN In) : SV_TARGET
{
    const float3 ray = normalize(In.ViewRay);
    // 空と地面（地平線の帯で混ぜる）と、太陽の円（空の分岐の Mie の散乱を使う）
    float3 mieScatter;
    float cloudAlpha;
    float3 color;
#if ENGINE_VOLUMETRIC_CLOUDS
    // 体積の雲の版でも、欄が 0 のフレームと大気の空が off のフレームは 2D の層で描く（SkyPass が版を選んだ後に欄が変わる事は無いが、念のため同じ絵にする）
    [branch]
    if (g_skyVolumetricCloudsEnabled != 0 && g_skyAtmosphereEnabled != 0)
    {
        color = EvaluateAtmosphereSkyRadiance(ray, mieScatter);
        const VolumetricCloud cloud = MarchVolumetricCloud(ray, In.Position.xy);
        color = cloud.scatteredLight + color * cloud.transmittance;
        mieScatter *= cloud.transmittance;
        cloudAlpha = 1.0f - cloud.transmittance;
    }
    else
    {
        color = EvaluateSkyRadiance(ray, mieScatter, cloudAlpha);
    }
#else
    color = EvaluateSkyRadiance(ray, mieScatter, cloudAlpha);
#endif
    AddSkySunDisk(ray, mieScatter, color);
    // 新しい空の星・月・暗い所の下限（9e2w の a④。off では何も足さない）。1 画素の角の大きさは、星と月の縁の幅に使う
    AddSkyCelestial(ray, length(fwidth(ray)), cloudAlpha, color);
    // 線形の値のまま出す（負の値と NaN の手前の値は 0 にする。場面の的は線形の HDR。9e1。前はここで平方根を取ってガンマへ戻していた）
    return float4(max(color, 0.0f), 1.0f);
}
