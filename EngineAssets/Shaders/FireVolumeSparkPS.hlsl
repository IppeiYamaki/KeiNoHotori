// 体積の火の火の粉（火の F4 の H5）: 板の真ん中ほど明るい、柔らかい光る点（加算のブレンドで足す）。
struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 Corner : TEXCOORD0;
    float3 Color : TEXCOORD1;
};

float4 main(PS_IN input) : SV_TARGET
{
    const float falloff = saturate(1.0f - dot(input.Corner, input.Corner));
    return float4(input.Color * falloff * falloff, 1.0f);
}
