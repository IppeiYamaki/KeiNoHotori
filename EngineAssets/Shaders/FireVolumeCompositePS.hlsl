// 体積の火: 半分の解像度の火の光と透過を、全解像度の場面の的へ戻す（乗算済みのアルファのブレンドで「光 + 後ろ × 透過」。頂点は FullScreenVS）。
// 近くの 4 点を双線形の重みで混ぜ、画素の距離に近い距離の点ほど重くする（薪の縁に炎がにじまない。E4）。
// Common.hlsli は b7 に SkyBuffer を持つので読まず、使う分だけを書く（FireVolumeSlicePS と同じ）。
cbuffer FireVolumeComposite : register(b7)
{
    uint g_compositeColorIndex;        // 半分の解像度の火の光と透過（Rgba16Float。PIXEL_SHADER_RESOURCE）
    uint g_compositeDistanceIndex;     // 全解像度のカメラからの距離（R32Float。PIXEL_SHADER_RESOURCE）
    uint2 g_compositeHalfSize;         // 半分の解像度の的の大きさ
    uint g_compositeHalfDistanceIndex; // 半分の解像度の距離（R32Float。PIXEL_SHADER_RESOURCE）
    uint3 g_compositePadding;
};

struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
};

float4 main(PS_IN input) : SV_TARGET
{
    Texture2D<float4> fireColor = ResourceDescriptorHeap[g_compositeColorIndex];
    Texture2D<float> distances = ResourceDescriptorHeap[g_compositeDistanceIndex];
    Texture2D<float> halfDistances = ResourceDescriptorHeap[g_compositeHalfDistanceIndex];
    const int2 pixel = int2(input.Position.xy);
    const float distance = distances.Load(int3(pixel, 0));

    // 全解像度の画素の中心を、半分の解像度のテクセルの位置へ（テクセルの中心が整数 + 0.5 の位置）
    const float2 halfPosition = input.Position.xy * 0.5f - 0.5f;
    const int2 base = int2(floor(halfPosition));
    const float2 fraction = halfPosition - float2(base);
    const int2 halfMax = int2(g_compositeHalfSize) - 1;
    float4 sum = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float weightSum = 0.0f;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const int2 offset = int2(i & 1, i >> 1);
        const int3 tapCell = int3(clamp(base + offset, int2(0, 0), halfMax), 0);
        const float4 tap = fireColor.Load(tapCell);
        const float tapDistance = halfDistances.Load(tapCell);
        const float bilinear = (offset.x == 1 ? fraction.x : 1.0f - fraction.x) * (offset.y == 1 ? fraction.y : 1.0f - fraction.y);
        // 距離の違いを、画素の距離に対する割合で比べる（遠くても近くても同じ効き方）
        const float difference = abs(tapDistance - distance) / max(distance, 1.0e-3f);
        const float weight = bilinear / (1.0e-3f + difference * difference * 100.0f);
        sum += tap * weight;
        weightSum += weight;
    }
    const float4 mixed = weightSum > 0.0f ? sum / weightSum : float4(0.0f, 0.0f, 0.0f, 1.0f);
    // A は「後ろを隠す割合」（1 − 透過）
    return float4(mixed.rgb, saturate(1.0f - mixed.a));
}
