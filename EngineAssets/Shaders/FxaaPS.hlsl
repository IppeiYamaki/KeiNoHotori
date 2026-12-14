// FXAA（PostEffectPass の最後の段。カメラの FXAA が on のフレームだけ描く）。合成が出した 8 ビットの中間の的（t5）を読み、輝度の差で縁を見つけて、
// 縁に直角の向きへ少しずらして読み直すことで、縁のぎざぎざを和らげて裏のバッファへ出す。縁の無い画素（コントラストが閾値より小さい）は、
// 中心の画素をそのまま出す（ビットまで変えない）。輝度は RGB から出し（アルファは使わない）、出す A は中心の画素の A のまま。
// ディザは合成で 8 ビットに丸める前に掛け終わっている（±1 段の揺らぎは、下のコントラストの閾値より十分小さいので縁と見ない）。
//
// 手順: 輝度からの早い抜け、細部のぼかし、縁の向き、縁に沿った探し、混ぜ。近くの 8 画素は座標を収めた Load で読み、輝度は Rec.709 の重みで出し、
//       縁の向きは D3D の画面の座標で決める。

#include "FullScreen.hlsli"

// 輝度の重み（Rec.709。ガンマの値のまま掛けるので、FXAA が前提にする見た目に近い輝度になる）
static const float3 FXAA_LUMA_WEIGHTS = float3(0.2126f, 0.7152f, 0.0722f);
// コントラストの閾値（十字の 5 画素の輝度の最大 − 最小が、max(この値, 相対の閾値 × 最大) より小さければ縁でない）
static const float FXAA_CONTRAST_THRESHOLD = 0.0833f;
static const float FXAA_RELATIVE_THRESHOLD = 0.166f;
// 細部のぼかしの強さ（0〜1。1 px の細い物と小さな明るい点を、どれだけ周りと混ぜるか）
static const float FXAA_SUBPIXEL_BLENDING = 0.75f;
// 縁に沿って探す歩の幅（画素の単位）と、端に届かなかったときに足す推測の幅（10 歩と推測 8。4 歩の軽い形は使わない）
static const uint FXAA_EDGE_STEP_COUNT = 10;
static const float FXAA_EDGE_STEPS[FXAA_EDGE_STEP_COUNT] = { 1.0f, 1.5f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 2.0f, 4.0f };
static const float FXAA_EDGE_GUESS = 8.0f;

// 中心と近くの 8 画素の輝度（north は画面の上、east は画面の右）
struct FXAA_LUMA_NEIGHBORHOOD
{
    float Center;
    float North;
    float East;
    float South;
    float West;
    float NorthEast;
    float NorthWest;
    float SouthEast;
    float SouthWest;
    float Highest;  // 十字の 5 画素の最大
    float Lowest;   // 十字の 5 画素の最小
    float Contrast; // 最大 − 最小
};

// 縁の向きと、ずらす側
struct FXAA_EDGE
{
    bool IsHorizontal;       // 横に伸びる縁（ずらすのは縦の向き）
    float PixelStep;         // ずらす向きの 1 画素（UV。横の縁なら縦、縦の縁なら横。符号がずらす側）
    float OppositeLuminance; // ずらす側の隣の輝度
    float Gradient;          // 中心とずらす側の隣の輝度の差の大きさ
};

float GetFxaaLuminance(float3 color)
{
    return dot(saturate(color), FXAA_LUMA_WEIGHTS);
}

// 画素の座標から offset だけ離れた画素を、座標を 0〜大きさ − 1 に収めて Load で読む（値がちょうどになり、画面の端は伸ばすのと同じになる）
float4 LoadFxaaPixel(int2 pixel, int2 offset, int2 lastPixel)
{
    return GetPostEffectSourceTexture().Load(int3(clamp(pixel + offset, int2(0, 0), lastPixel), 0));
}

float LoadFxaaLuminance(int2 pixel, int2 offset, int2 lastPixel)
{
    return GetFxaaLuminance(LoadFxaaPixel(pixel, offset, lastPixel).rgb);
}

// UV の位置を s1 の線形で読んだ輝度（縁に沿った探しで、縁の両側の画素の間を読む）
float SampleFxaaLuminance(float2 uv)
{
    return GetFxaaLuminance(GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, uv, 0).rgb);
}

FXAA_LUMA_NEIGHBORHOOD LoadFxaaNeighborhood(int2 pixel, int2 lastPixel, float center)
{
    FXAA_LUMA_NEIGHBORHOOD luma;
    luma.Center = center;
    luma.North = LoadFxaaLuminance(pixel, int2(0, -1), lastPixel);
    luma.East = LoadFxaaLuminance(pixel, int2(1, 0), lastPixel);
    luma.South = LoadFxaaLuminance(pixel, int2(0, 1), lastPixel);
    luma.West = LoadFxaaLuminance(pixel, int2(-1, 0), lastPixel);
    luma.NorthEast = LoadFxaaLuminance(pixel, int2(1, -1), lastPixel);
    luma.NorthWest = LoadFxaaLuminance(pixel, int2(-1, -1), lastPixel);
    luma.SouthEast = LoadFxaaLuminance(pixel, int2(1, 1), lastPixel);
    luma.SouthWest = LoadFxaaLuminance(pixel, int2(-1, 1), lastPixel);
    luma.Highest = max(max(max(luma.North, luma.East), max(luma.South, luma.West)), luma.Center);
    luma.Lowest = min(min(min(luma.North, luma.East), min(luma.South, luma.West)), luma.Center);
    luma.Contrast = luma.Highest - luma.Lowest;
    return luma;
}

bool ShouldSkipFxaaPixel(FXAA_LUMA_NEIGHBORHOOD luma)
{
    return luma.Contrast < max(FXAA_CONTRAST_THRESHOLD, FXAA_RELATIVE_THRESHOLD * luma.Highest);
}

// 細部のぼかしの量（近くの 8 画素のテントの平均と中心の差を、コントラストの割合にし、smoothstep の二乗にする）
float GetFxaaPixelBlendFactor(FXAA_LUMA_NEIGHBORHOOD luma)
{
    float filter = 2.0f * (luma.North + luma.East + luma.South + luma.West);
    filter += luma.NorthEast + luma.NorthWest + luma.SouthEast + luma.SouthWest;
    filter *= 1.0f / 12.0f;
    filter = saturate(abs(filter - luma.Center) / luma.Contrast);
    const float blendFactor = smoothstep(0.0f, 1.0f, filter);
    return blendFactor * blendFactor * FXAA_SUBPIXEL_BLENDING;
}

// 縁の向き（横と縦の 2 次の差の大きい方）と、ずらす側（中心との輝度の差の大きい隣の側）を決める
FXAA_EDGE DetermineFxaaEdge(FXAA_LUMA_NEIGHBORHOOD luma, float2 texel)
{
    FXAA_EDGE edge;
    const float horizontal =
        abs(luma.North + luma.South - 2.0f * luma.Center) * 2.0f +
        abs(luma.NorthEast + luma.SouthEast - 2.0f * luma.East) +
        abs(luma.NorthWest + luma.SouthWest - 2.0f * luma.West);
    const float vertical =
        abs(luma.East + luma.West - 2.0f * luma.Center) * 2.0f +
        abs(luma.NorthEast + luma.NorthWest - 2.0f * luma.North) +
        abs(luma.SouthEast + luma.SouthWest - 2.0f * luma.South);
    edge.IsHorizontal = horizontal >= vertical;
    // 正の側は、横の縁なら画面の上（UV の −y）、縦の縁なら画面の右（UV の +x）
    const float positiveLuminance = edge.IsHorizontal ? luma.North : luma.East;
    const float negativeLuminance = edge.IsHorizontal ? luma.South : luma.West;
    const float positiveGradient = abs(positiveLuminance - luma.Center);
    const float negativeGradient = abs(negativeLuminance - luma.Center);
    const bool isPositive = positiveGradient >= negativeGradient;
    const float step = edge.IsHorizontal ? -texel.y : texel.x;
    edge.PixelStep = isPositive ? step : -step;
    edge.OppositeLuminance = isPositive ? positiveLuminance : negativeLuminance;
    edge.Gradient = isPositive ? positiveGradient : negativeGradient;
    return edge;
}

// 縁に沿って両向きに歩き、近い方の端までの距離から、縁の混ぜの量を決める（中心が縁のどちら側かが合わなければ 0）
float GetFxaaEdgeBlendFactor(FXAA_LUMA_NEIGHBORHOOD luma, FXAA_EDGE edge, float2 uv, float2 texel)
{
    // 縁の上（中心とずらす側の隣の境目）から歩き始める
    float2 edgeUv = uv;
    float2 edgeStep;
    if (edge.IsHorizontal)
    {
        edgeUv.y += edge.PixelStep * 0.5f;
        edgeStep = float2(texel.x, 0.0f);
    }
    else
    {
        edgeUv.x += edge.PixelStep * 0.5f;
        edgeStep = float2(0.0f, texel.y);
    }
    const float edgeLuminance = (luma.Center + edge.OppositeLuminance) * 0.5f;
    const float gradientThreshold = edge.Gradient * 0.25f;

    float2 positiveUv = edgeUv + edgeStep * FXAA_EDGE_STEPS[0];
    float positiveDelta = SampleFxaaLuminance(positiveUv) - edgeLuminance;
    bool isPositiveAtEnd = abs(positiveDelta) >= gradientThreshold;
    float2 negativeUv = edgeUv - edgeStep * FXAA_EDGE_STEPS[0];
    float negativeDelta = SampleFxaaLuminance(negativeUv) - edgeLuminance;
    bool isNegativeAtEnd = abs(negativeDelta) >= gradientThreshold;
    [unroll]
    for (uint i = 1; i < FXAA_EDGE_STEP_COUNT; ++i)
    {
        if (!isPositiveAtEnd)
        {
            positiveUv += edgeStep * FXAA_EDGE_STEPS[i];
            positiveDelta = SampleFxaaLuminance(positiveUv) - edgeLuminance;
            isPositiveAtEnd = abs(positiveDelta) >= gradientThreshold;
        }
        if (!isNegativeAtEnd)
        {
            negativeUv -= edgeStep * FXAA_EDGE_STEPS[i];
            negativeDelta = SampleFxaaLuminance(negativeUv) - edgeLuminance;
            isNegativeAtEnd = abs(negativeDelta) >= gradientThreshold;
        }
    }
    if (!isPositiveAtEnd)
    {
        positiveUv += edgeStep * FXAA_EDGE_GUESS;
    }
    if (!isNegativeAtEnd)
    {
        negativeUv -= edgeStep * FXAA_EDGE_GUESS;
    }

    const float positiveDistance = edge.IsHorizontal ? positiveUv.x - uv.x : positiveUv.y - uv.y;
    const float negativeDistance = edge.IsHorizontal ? uv.x - negativeUv.x : uv.y - negativeUv.y;
    const bool isPositiveNearer = positiveDistance <= negativeDistance;
    const float shortestDistance = isPositiveNearer ? positiveDistance : negativeDistance;
    const bool deltaSign = isPositiveNearer ? positiveDelta >= 0.0f : negativeDelta >= 0.0f;
    // 近い端の側で、縁の輝度に対する向きが中心と同じなら、中心は縁から離れている（混ぜない）
    float blendFactor = 0.0f;
    if (deltaSign != (luma.Center - edgeLuminance >= 0.0f))
    {
        blendFactor = 0.5f - shortestDistance / (positiveDistance + negativeDistance);
    }
    return blendFactor;
}

float4 main(VS_FULL_SCREEN_OUT In) : SV_TARGET
{
    uint width;
    uint height;
    GetPostEffectSourceTexture().GetDimensions(width, height);
    const int2 lastPixel = int2(width, height) - int2(1, 1);
    const int2 pixel = int2(In.Position.xy);
    const float2 texel = 1.0f / float2(width, height);
    // 画素の中心の UV（SV_POSITION は画素の中心を指す）
    const float2 uv = In.Position.xy * texel;

    const float4 center = LoadFxaaPixel(pixel, int2(0, 0), lastPixel);
    const FXAA_LUMA_NEIGHBORHOOD luma = LoadFxaaNeighborhood(pixel, lastPixel, GetFxaaLuminance(center.rgb));
    float4 result = center;
    if (!ShouldSkipFxaaPixel(luma))
    {
        const float pixelBlend = GetFxaaPixelBlendFactor(luma);
        const FXAA_EDGE edge = DetermineFxaaEdge(luma, texel);
        const float edgeBlend = GetFxaaEdgeBlendFactor(luma, edge, uv, texel);
        const float finalBlend = max(pixelBlend, edgeBlend);
        float2 blendUv = uv;
        if (edge.IsHorizontal)
        {
            blendUv.y += edge.PixelStep * finalBlend;
        }
        else
        {
            blendUv.x += edge.PixelStep * finalBlend;
        }
        // アルファは変えない（輝度を A に入れない。合成の A は場面の A）
        result = float4(GetPostEffectSourceTexture().SampleLevel(g_LinearClampSampler, blendUv, 0).rgb, center.a);
    }
    return result;
}
