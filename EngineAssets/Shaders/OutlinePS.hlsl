// 標準の Outline シェーダーのピクセルシェーダー。輪郭線の色をそのまま出す（テクスチャは読まない。MME の輪郭線と同じ）。
// 色の A が 1 未満なら、OutlinePass のブレンドで後ろの色と混ざる。

#include "Common.hlsli"

struct PS_IN
{
    float4 Position : SV_POSITION;
};

float4 main(PS_IN In) : SV_TARGET
{
    // 光と混ぜる材質（MToon の「光と混ぜる」。9m4）: 法線を見ずに、光の色と環境光の和（1 で切る）を色に掛ける。割合 0 の材質は、決めた色のまま
    if (g_outlineLightingMix > 0.0f)
    {
        return float4(g_outlineColor.rgb * lerp(1.0f.xxx, saturate(g_lightColor.rgb + g_ambientColor.rgb), g_outlineLightingMix), g_outlineColor.a);
    }
    return g_outlineColor;
}
