// 稲妻の帯（LightningPass。天気の見た目の w4）: 帯の真ん中ほど明るい光（加算で足す。HDR で 1 を超え、ブルームで光る）。
cbuffer LightningBuffer : register(b7)
{
    float4 g_lnPoints[12];
    float3 g_lnColor;
    float g_lnWidth;
};

struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 Corner : TEXCOORD0;
};

float4 main(PS_IN input) : SV_TARGET
{
    // 横の真ん中に細い芯、外へ柔らかく広がる光
    const float distanceFromCore = abs(input.Corner.x);
    const float core = saturate(1.0f - distanceFromCore * 4.0f);
    const float glow = (1.0f - distanceFromCore) * (1.0f - distanceFromCore) * 0.25f;
    return float4(g_lnColor * (core + glow), 1.0f);
}
