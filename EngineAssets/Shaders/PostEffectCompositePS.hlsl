// ポストエフェクトの合成（PostEffectPass の段）。場面の的の色（t5）に、ブルームの 0 段（t6）× 強さを足し、出口の色を掛けて、裏のバッファへ出す
// （FXAA が on なら、8 ビットの中間の的へ出し、FxaaPS が裏のバッファへ出す）。
// 夜の青み（強さが 0 でなければ、露出の前の明るさが暗い所ほど、色を薄くして青みへ寄せる。9e5c。PostEffectExposure.hlsli）を掛けてから、
// 出口の色: 露出（手の露出 × 自動の露出の倍率。9e5c）を掛けてから出口の曲線（方式で選ぶ。ToneMapping.hlsli の ApplyToneMapping。切るだけの方式は何もしない。9e1）、彩度（g_saturation が 1 でなければ、BT.601 の
// 重みの灰色と混ぜる）、粒（g_filmGrain が 0 でなければ、UV × 1920 の乱数を -1〜1 にして足す。時間では動かない）、ガンマ（g_outputGamma が 1 でなければ、
// 1 / ガンマ 乗）、ディザが on なら画素の位置で決まる揺らぎ（ApplyOutputDitherPS）の順（彩度 → 粒 → ガンマの順。ディザは 8 ビットに丸める直前なので
// 最後）。1 を超えた分は、8 ビットの出す先に書くときに 1 に切れる（肩の始まりが 1 より小さければ、肩の曲線は 1 を超えないので
// 切れない。肩の始まりが 1 なら、肩の方式でも切るだけ）。露出の既定の 1 は、掛けても値が変わらない。
// g_bloomShowOnly が 1 なら、ブルームだけを出す（Debug の確かめ用。出口の色は同じく掛ける）。アルファには何も掛けず、場面の A をそのまま出す。

#include "FullScreen.hlsli"
#include "ColorSpace.hlsli"
#include "ToneMapping.hlsli"
#include "PostEffectExposure.hlsli"

// 0〜1 の乱数（sin の hash）
float PostEffectRandomPS(float2 uv)
{
    return frac(sin(dot(uv, float2(12.9898f, 78.233f))) * 43758.5453f);
}

float4 main(VS_FULL_SCREEN_OUT In) : SV_TARGET
{
    // 場面の的は裏のバッファと同じ大きさなので、画素の中心ちょうどを Load で読む（位置がずれない）
    const float4 scene = GetPostEffectSourceTexture().Load(int3(In.Position.xy, 0));
    // ブルームを描かないフレームは強さ 0 で、番号 6 には PostEffectPass が 1×1 の白を置く（場面の色を置くと、場面の的の inf × 0 が NaN になり黒く出る）。
    // 露出の既定の 1 を掛けても、値は変わらない
    const float3 bloom = GetBloomTexture().SampleLevel(g_LinearClampSampler, In.TexCoord, 0).rgb * g_bloomIntensity;
    float3 color = ApplyNightTintPS(g_bloomShowOnly != 0 ? bloom : scene.rgb + bloom) * GetPostEffectExposurePS();
    color = ApplyToneMapping(color, g_toneMappingMode, g_toneMappingShoulderStart);
    // 線形の値を、画面に出す見た目の色（sRGB の値）にする（0〜1 に収めてから。9e1）。ここから後（彩度・粒・ガンマ・ディザ）は見た目の色で掛ける
    color = LinearToSrgb(saturate(color));
    // 彩度・粒・ガンマ。既定の値（1、0、1）では式を通さない（lerp(g, c, 1) や pow(c, 1) は、丸めで c とビットまで同じにならないことがあるため、
    // 分岐で外す。既定の値のカメラの絵が、この 3 つの式を入れる前とビットまで同じ、の決まりを保つ）
    if (g_saturation != 1.0f)
    {
        const float gray = dot(color, float3(0.299f, 0.587f, 0.114f));
        color = lerp(float3(gray, gray, gray), color, g_saturation);
    }
    if (g_filmGrain != 0.0f)
    {
        const float noise = PostEffectRandomPS(In.TexCoord * 1920.0f) * 2.0f - 1.0f; // -1〜1
        color += noise * g_filmGrain;
    }
    if (g_outputGamma != 1.0f)
    {
        color = pow(max(color, 0.0f), 1.0f / max(g_outputGamma, 0.01f));
    }
    if (g_ditherEnabled != 0)
    {
        color = ApplyOutputDitherPS(color, In.Position.xy);
    }
    return float4(color, scene.a);
}
