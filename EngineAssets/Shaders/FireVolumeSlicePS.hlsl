// 体積の火の Debug の断面: 温度（黒 → 赤 → 黄 → 白）か速度（向きを色に）を描く。NaN と無限は赤紫で知らせる。
cbuffer FireVolumeSlice : register(b7)
{
    float3 g_sliceBoxMin;
    float g_slicePosition;
    float3 g_sliceBoxSize;
    uint g_sliceMode;
    uint g_sliceTextureIndex;
    uint3 g_slicePadding;
};

SamplerState g_sliceSampler : register(s1);

static const uint SLICE_MODE_VELOCITY = 2;

float4 main(float4 position : SV_POSITION, float3 uvw : TEXCOORD0) : SV_TARGET
{
    Texture3D<float4> source = ResourceDescriptorHeap[g_sliceTextureIndex];
    // 3D テクスチャの y は箱の上向きと同じ
    const float3 value = source.SampleLevel(g_sliceSampler, uvw, 0.0f).xyz;
    if (any(value != value) || any(abs(value) > 1.0e4f))
    {
        return float4(1.0f, 0.0f, 1.0f, 1.0f);
    }
    if (g_sliceMode == SLICE_MODE_VELOCITY)
    {
        return float4(saturate(value * 0.25f + 0.5f), 0.9f);
    }
    const float heat = saturate(value.x / 2.0f);
    const float3 color = float3(saturate(heat * 3.0f), saturate(heat * 3.0f - 1.0f), saturate(heat * 3.0f - 2.0f));
    return float4(color, 0.25f + 0.75f * saturate(heat * 4.0f));
}
