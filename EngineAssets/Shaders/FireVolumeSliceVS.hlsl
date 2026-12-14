// 体積の火の Debug の断面: 火の箱の中の、奥行きを決めた 1 枚の板を描く（頂点は SV_VertexID から作る）。
// Common.hlsli は b7 に SkyBuffer を持つので読まず、使う分だけ同じ並びで書く（行列は Common.hlsli と同じ行優先）
#pragma pack_matrix(row_major)

cbuffer FrameBuffer : register(b0)
{
    float4x4 g_viewProjection;
};

cbuffer FireVolumeSlice : register(b7)
{
    float3 g_sliceBoxMin;
    float g_slicePosition;
    float3 g_sliceBoxSize;
    uint g_sliceMode;
    uint g_sliceTextureIndex;
    uint3 g_slicePadding;
};

struct VS_OUT
{
    float4 Position : SV_POSITION;
    float3 Uvw : TEXCOORD0;
};

VS_OUT main(uint vertexId : SV_VertexID)
{
    const float2 corner = float2((vertexId >> 1) & 1, vertexId & 1);
    const float3 uvw = float3(corner.x, corner.y, g_slicePosition);
    VS_OUT output;
    output.Position = mul(float4(g_sliceBoxMin + uvw * g_sliceBoxSize, 1.0f), g_viewProjection);
    output.Uvw = uvw;
    return output;
}
