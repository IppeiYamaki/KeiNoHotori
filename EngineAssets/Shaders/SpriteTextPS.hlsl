// 標準の SpriteText シェーダーのピクセルシェーダー。画面の字の四角（UiText が積む SpriteItem）を、字のアトラス（t0。R8 の SDF）から描く。
// 色の式は SpriteTextShading.hlsli（WorldTextPS と共有する）。混ぜ方（乗算済みでないアルファ）と深度は、SpritePass が置く。
#include "Common.hlsli"
#include "SpriteTextShading.hlsli"

struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
    float4 Color : COLOR0;            // 字の色（乗算済みでないアルファ）
    float4 OutlineColor : COLOR1;     // 縁取りの色（A が 0 なら縁取りなし）
    float4 TextParams : TEXCOORD1;    // x: 縁取りの外の縁の SDF の値（0.5 なら縁取りなし）。y: 上に重ねる字の色の A（縁取りだけを先に描く回）
};

float4 main(PS_IN In) : SV_TARGET
{
    // 字のアトラスは基本色のテクスチャと同じ番号 0 に置く（SpritePass が、ページが同じ続きごとに置く）。R に SDF が入っている
    const float distance = GetBaseColorTexture().Sample(g_LinearClampSampler, In.TexCoord).r;
    return ShadeDistanceFieldText(distance, In.Color, In.OutlineColor, In.TextParams.x, In.TextParams.y);
}
