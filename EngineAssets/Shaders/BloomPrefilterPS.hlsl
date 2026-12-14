// ブルームの抽出（PostEffectPass の 1 段目）。場面の的の色（t5）を 4 回読んで平均し（出す 0 段は場面の 1/2 の大きさ）、
// RGB の最大に露出（手の露出 g_exposure × 自動の露出の倍率。9e1、9e5c。PostEffectExposure.hlsli）を掛けた明るさが閾値（g_bloomThreshold）を超えた分の割合だけを残す（硬い閾値。閾値以下は、ちょうど 0）。
// 出す色には露出を掛けない（合成が、場面とブルームの和に 1 回だけ掛ける）。
// やわらかい膝（g_bloomSoftKnee が 0 より大きいとき）: 閾値 ± 膝（閾値 × g_bloomSoftKnee）の間を 2 次の曲線でつなぎ、閾値の少し下から光り始める
// （明るい所の縁が、急に切れずになだらかになる）。

#include "FullScreen.hlsli"
#include "PostEffectExposure.hlsli"

float4 main(VS_FULL_SCREEN_OUT In) : SV_TARGET
{
    const float3 color = SampleBloomBox4PS(In.TexCoord);
    const float brightness = max(color.r, max(color.g, color.b)) * GetPostEffectExposurePS();
    // 0 で割らないように、明るさは小さい値で止める（明るさ 0 の画素は、閾値を超えないので 0 になる）
    float contribution = max(brightness - g_bloomThreshold, 0.0f) / max(brightness, 1e-4f);
    const float knee = g_bloomThreshold * g_bloomSoftKnee;
    if (knee > 0.0f)
    {
        // やわらかい膝の 4 行（膝が 0 のとき（膝の割合が 0 か、閾値が 0）は、4 × 膝で割らないように通さない）
        float soft = clamp(brightness - g_bloomThreshold + knee, 0.0f, 2.0f * knee);
        soft = soft * soft / (4.0f * knee);
        contribution = max(brightness - g_bloomThreshold, soft) / max(brightness, 1e-4f);
    }
    return float4(color * contribution, 1.0f);
}
