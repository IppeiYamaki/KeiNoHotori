// 稲妻の帯（LightningPass。天気の見た目の w4）: 折れ線の区間 1 つ = 1 つのインスタンス、4 頂点の帯。カメラを向く板を、区間の向きに伸ばす（帯の幅は g_lnWidth）。
// 点と色は b7（LightningBuffer。C++ の LightningCB）。Common.hlsli は b7 に SkyBuffer を持つので読まず、使う分だけ同じ並びで書く（GpuParticleVS と同じ形）。
#pragma pack_matrix(row_major)

static const uint LIGHTNING_MAX_POINTS = 12; // 折れ線の点の数の上限（C++ の kLightningMaxPoints と同じ）

cbuffer FrameBuffer : register(b0)
{
    float4x4 g_viewProjection;
    float3 g_cameraPosition;
    float g_time;
};

cbuffer LightningBuffer : register(b7)
{
    float4 g_lnPoints[LIGHTNING_MAX_POINTS]; // 点（xyz。w は使わない）
    float3 g_lnColor;                        // 光る色（HDR）
    float g_lnWidth;                         // 帯の幅（m）
};

struct VS_OUT
{
    float4 Position : SV_POSITION;
    float2 Corner : TEXCOORD0; // 帯の中の位置（x は −1〜1 の横、y は 0〜1 の区間の中）
};

VS_OUT main(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    const float3 start = g_lnPoints[instanceId].xyz;
    const float3 end = g_lnPoints[instanceId + 1].xyz;
    const float2 corner = float2(((vertexId >> 1) & 1) * 2.0f - 1.0f, (float)(vertexId & 1));
    const float3 along = end - start;
    const float3 position = start + along * corner.y;
    float3 across = cross(along, g_cameraPosition - position);
    across = length(across) > 1.0e-4f ? normalize(across) : float3(1.0f, 0.0f, 0.0f);
    VS_OUT output;
    output.Position = mul(float4(position + across * corner.x * g_lnWidth * 0.5f, 1.0f), g_viewProjection);
    output.Corner = corner;
    return output;
}
