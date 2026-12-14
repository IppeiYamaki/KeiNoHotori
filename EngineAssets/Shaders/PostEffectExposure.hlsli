// ポストエフェクトの露出（手の露出 × 自動の露出の倍率。9e5c）と、夜の青み（9e5c）。合成（PostEffectCompositePS）とブルームの抽出（BloomPrefilterPS）が読む。
// PostEffectBuffer（Common.hlsli の b6）を読むので、Common.hlsli の後に include する。
// 自動の露出が off の視点（g_autoExposureEnabled が 0）は、手の露出だけを返し、値のバッファを読まない（9e5c の前とビットまで同じ）。
// 夜の青みの強さが 0 の視点は、色を変えない（同じ）。
#ifndef ENGINE_POST_EFFECT_EXPOSURE_HLSLI
#define ENGINE_POST_EFFECT_EXPOSURE_HLSLI

// 場面の色に掛ける露出（手の露出 × 自動の露出の倍率。倍率は、視点ごとの値のバッファの 0 番。PostEffectPass が、この視点で計算シェーダーに書かせた物）
float GetPostEffectExposurePS()
{
    float exposure = g_exposure;
    if (g_autoExposureEnabled != 0u)
    {
        const StructuredBuffer<float> values = ResourceDescriptorHeap[g_autoExposureBufferIndex];
        exposure *= values[0];
    }
    return exposure;
}

// 夜の青み: 露出を掛ける前の色の明るさ（Rec.709 の重み）が、始まる明るさ（g_nightTintStart）より暗いほど、色を薄くして青みの色へ寄せる
// （全部青みになる明るさ g_nightTintFull までの間は、明るさの log2 でなめらかにつなぐ）。寄せる先は、同じ明るさの青みの色（明るさは変えない）。
// 露出の前の明るさで決めるので、自動の露出が夜を明るくしても、夜の色は残る
float3 ApplyNightTintPS(float3 color)
{
    float3 result = color;
    if (g_nightTintStrength > 0.0f)
    {
        const float3 weights = float3(0.2126f, 0.7152f, 0.0722f);
        const float luminance = max(dot(color, weights), 0.0f);
        // 始まる明るさと、全部青みになる明るさの log2 の差（全部の方が明るくても、割る数が 0 にならないように下限を置く。そのときは段の形で切り替わる）
        const float span = max(log2(g_nightTintStart) - log2(g_nightTintFull), 1e-3f);
        const float amount = saturate((log2(g_nightTintStart) - log2(max(luminance, 1e-8f))) / span) * g_nightTintStrength;
        const float3 tint = g_nightTintColor / max(dot(g_nightTintColor, weights), 1e-6f);
        result = lerp(color, tint * luminance, amount);
    }
    return result;
}

#endif // ENGINE_POST_EFFECT_EXPOSURE_HLSLI
