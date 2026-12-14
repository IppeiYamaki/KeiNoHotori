// 多重サンプル（MSAA）の場面の的の色を、1 サンプルの的へ解決する全画面の三角形のピクセルシェーダー（SceneTargetPass::ResolveColor。頂点のシェーダーは FullScreenVS。9aa）。
// 番号 5（ポストエフェクトの入力。Common.hlsli の g_postEffectSourceTextureIndex）に、多重サンプルの色（Texture2DMS）を置く。
// 画面に出る色に合わせて解決する（場面の色は線形の値。9e1。合成が露出と出口の曲線を掛ける前の値なので、解決の式を出口に合わせる。
// 露出と出口の方式は PostEffectBuffer（b6）から読む。PostEffectPass は定数を書いてから解決を呼ぶ）:
// - 出口が切るだけか肩の曲線（TONE_MAPPING_NONE / SHOULDER）: サンプルの色に露出を掛けて 0〜1 に切り（画面に出るときに切られる範囲）、その平均を露出で割って戻す。
//   1 を超える分（ブルームの元）と 0 より下の分は、全部のサンプルがそうである分だけを足し戻す（1 を超える分は、サンプルごとの「1 を超えた分」の一番小さい値。
//   0 より下の分は、「0 より下の分」の一番 0 に近い値）。全部のサンプルが同じ色の画素は、その色のまま（明るい所の内側は、1 を超える値のまま残る）。明るい物の縁の画素は、
//   明るいサンプルを白（1）として混ぜた色になる（1 を超える値のまま平均すると、縁の画素がほとんど白になり、縁の段が残る）。白と黒の半々の画素は 0.5（画面の値で約 0.74。
//   9aa の、ガンマ 2.2 を解いて平均した式とほぼ同じ線の重さ）。肩の曲線では、どのサンプルも露出後 1 以上の縁が暗い側の色になる（肩の後の差は小さい。肩の始まり 0.8 で、
//   3.0 と 1.0 の半々の画素は 247 / 255、理想（サンプルごとに曲線を掛けた平均）は 251）。
// - 出口が有理式の S 字（TONE_MAPPING_FILMIC）: サンプルの色に露出を掛けて S 字を掛け（0〜白の明るさ 8 に収めてから）、その平均を S 字の逆で戻して、露出で割る
//   （理想と同じ。8.0 と 0.0 の半々の画素は 188 / 255）。8 を超える分と 0 より下の分は、上と同じく全部のサンプルに共通な分だけを足し戻す。
// 露出がごく小さいとき（MSAA_RESOLVE_MIN_EXPOSURE より下。画面は黒）は、値をそのまま平均する。A は値をそのまま平均する。
// 読んだ色は、16 ビットの小数の有限の範囲に収めてから使う（D3D の max と min は NaN でない方を返すので、NaN は下限になる）。

#include "FullScreen.hlsli"
#include "ToneMapping.hlsli"

// R16G16B16A16_FLOAT（場面の的）の有限の最大
static const float MSAA_RESOLVE_MAX_VALUE = 65504.0f;
// これより小さい露出では、露出で割らずに値をそのまま平均する（画面は黒。割り算の桁が壊れないように）
static const float MSAA_RESOLVE_MIN_EXPOSURE = 1e-6f;

float4 main(VS_FULL_SCREEN_OUT In) : SV_TARGET
{
    uint width;
    uint height;
    uint sampleCount;
    GetPostEffectSourceMultisampleTexture().GetDimensions(width, height, sampleCount);
    const int2 pixel = int2(In.Position.xy);
    const float exposure = g_exposure;
    const bool isFilmic = g_toneMappingMode == TONE_MAPPING_FILMIC;
    float3 clippedSum = 0.0f;
    float3 filmicSum = 0.0f;
    float3 commonAboveWhite = MSAA_RESOLVE_MAX_VALUE;
    float3 plainSum = 0.0f;
    float3 commonAboveOne = MSAA_RESOLVE_MAX_VALUE;
    float3 commonBelowZero = -MSAA_RESOLVE_MAX_VALUE;
    float alphaSum = 0.0f;
    for (uint sampleIndex = 0; sampleIndex < sampleCount; ++sampleIndex)
    {
        const float4 value = GetPostEffectSourceMultisampleTexture().Load(pixel, sampleIndex);
        const float3 color = min(max(value.rgb, -MSAA_RESOLVE_MAX_VALUE), MSAA_RESOLVE_MAX_VALUE);
        const float3 exposed = color * exposure;
        clippedSum += saturate(exposed);
        commonAboveOne = min(commonAboveOne, max(exposed - 1.0f, 0.0f));
        commonBelowZero = max(commonBelowZero, min(exposed, 0.0f));
        filmicSum += ApplyToneMappingFilmic(exposed);
        commonAboveWhite = min(commonAboveWhite, max(exposed - TONE_MAPPING_FILMIC_WHITE, 0.0f));
        plainSum += color;
        alphaSum += value.a;
    }
    const float sampleCountAsFloat = float(sampleCount);
    // 露出を掛けた値で平均して、露出で割って戻す（合成がもう一度露出を掛ける）。切るだけと肩は 0〜1 に切った平均、S 字は曲線を掛けた平均を逆で戻した値
    float3 resolved = plainSum / sampleCountAsFloat;
    if (exposure >= MSAA_RESOLVE_MIN_EXPOSURE)
    {
        const float3 exposedAverage = isFilmic ? InvertToneMappingFilmic(filmicSum / sampleCountAsFloat) + commonAboveWhite + commonBelowZero
                                               : clippedSum / sampleCountAsFloat + commonAboveOne + commonBelowZero;
        resolved = exposedAverage / exposure;
    }
    return float4(resolved, alphaSum / sampleCountAsFloat);
}
