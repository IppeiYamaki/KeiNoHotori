// ブルームの縮小（PostEffectPass の 2 段目から）。1 つ前の段（t5）を 4 回読んで平均し、半分の大きさの段へ出す。

#include "FullScreen.hlsli"

float4 main(VS_FULL_SCREEN_OUT In) : SV_TARGET
{
    return float4(SampleBloomBox4PS(In.TexCoord), 1.0f);
}
